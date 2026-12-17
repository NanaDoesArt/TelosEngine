#include "Tests.h"
#include "ReflectionTests.h"

#include "CodeGeneration.h"
#include "ReflectionRegistry.h"
#include "TypeInspection.h"
#include "TypeRegistration.h"
#include "Serialization.h"
#include "Object/ObjectVisitation.h"
#include "Templates/SharedObjectPtr.h"
#include "Templates/WeakObjectPtr.h"

#include <cstdint>

namespace ReflectionTest
{
    // ==========================================================================
    // Types used by the value, property and registry checks.
    // ==========================================================================

    enum class EColor : uint8_t
    {
        Red,
        Green,
        Blue
    };

    enum class EDefaultMode { Idle, Active };
    enum class EUnsignedQuality : uint8_t { Low, High };
    enum class ESignedOffset : int16_t { Negative, Positive };

    struct FInner
    {
        int32_t Value = 0;

        bool operator==(const FInner&) const = default;
    };

    // A three-level reference chain. Each level owns exactly one member, so the member
    // pointers used below are real bindings.
    struct FMiddle
    {
        FInner Inner;
    };

    struct FTop
    {
        FMiddle Middle;
    };

    // A second owner of FInner, used for the cross-module unregistration check.
    struct FHolder
    {
        FInner Inner;
    };

    // Deliberately has no operator== and a const member, so Copy and Identical are
    // absent: the registry must keep a descriptor whose operations are partial.
    struct FOuter
    {
        int32_t Count = 0;
        FInner Inner;
        float Scale = 1.0f;
        const int32_t ReadOnly = 7;
        EColor Color = EColor::Red;
    };

    // ==========================================================================
    // Types used by the macro, inspection and code-generation checks.
    // ==========================================================================

    struct FPlayerData
    {
        int32_t Health = 100;
        FString Name;
    };

    struct FSerializableNested
    {
        float Exposure = 1.0f;
        uint32_t Seed = 0;
    };

    struct FMapOnly
    {
        TMap<int32_t, int32_t> Values;
    };

    struct FSerializableRoot
    {
        FSerializableNested Nested;
        FString Label;
        bool bEnabled = false;
        EDefaultMode Mode = EDefaultMode::Idle;
        EUnsignedQuality Quality = EUnsignedQuality::Low;
        ESignedOffset Offset = ESignedOffset::Negative;
        TArray<int32_t> Values;
        TArray<FSerializableNested> History;
        TArray<ESignedOffset> Offsets;
        TArray<uint8_t> EmptyValues;
        TMap<FString, int32_t> Scores;
        TMap<int32_t, FSerializableNested> Records;
    };

    struct FEmpty
    {
        int32_t Value = 0;
    };

    // ==========================================================================
    // Visitation fixture.
    //
    // The reference is declared in the metadata, not inferred from the member type: the
    // property is built with RREFLECT_PROPERTY_REF, which records the accessor that reads
    // the pointer out of the member. FEngineObjectRef is an ordinary struct; nothing here
    // depends on the pointer being the first member or on ETypeKind::Class.
    // ==========================================================================

    struct FEngineObjectRef
    {
        RObject* Object = nullptr;
    };

    struct FVisitable
    {
        FEngineObjectRef EngineRef;
    };

    struct FVisitableTree
    {
        FVisitable Child;
        TArray<FVisitable> Children;
        TMap<int32_t, FVisitable> NamedChildren;
    };

    // A map key that itself contains an engine reference. Keys are visitor-reachable state:
    // skipping them missed references stored in structured keys.
    struct FVisitableKey
    {
        FEngineObjectRef EngineRef;
        int32_t Id = 0;

        bool operator==(const FVisitableKey& Other) const
        {
            return Id == Other.Id;
        }
    };
}

namespace eastl
{
    template <>
    struct hash<ReflectionTest::FVisitableKey>
    {
        size_t operator()(const ReflectionTest::FVisitableKey& Key) const
        {
            return static_cast<size_t>(static_cast<uint32_t>(Key.Id));
        }
    };
}

namespace ReflectionTest
{
    // Declared after the key's hash so instantiating TMap<FVisitableKey, ...> does not
    // specialize eastl::hash too late.
    struct FVisitableKeyedTree
    {
        TMap<FVisitableKey, FVisitable> Entries;
    };

    struct FSharedReferenceContainers
    {
        TSharedObjectPtr<RObject> Single;
        TArray<TSharedObjectPtr<RObject>> Array;
        TMap<int32_t, TSharedObjectPtr<RObject>> Map;
    };

    // ==========================================================================
    // Atomic-teardown fixture: two types in one module, one of them referred to from
    // another module. A refused teardown must remove neither.
    // ==========================================================================

    struct FAtomicFree
    {
        int32_t Value = 0;
    };

    struct FAtomicPinned
    {
        int32_t Value = 0;
    };

    struct FAtomicPinHolder
    {
        FAtomicPinned Pinned;
    };
}

namespace
{
    int32_t GVisitorCalls = 0;
    
    void* ReturnNullEngineReference(const void* Instance)
    {
        (void)Instance;
        return nullptr;
    }


    void CountEngineReference(RObject* Object, const FPropertyInfo& Property)
    {
        (void)Object;
        (void)Property;
        ++GVisitorCalls;
    }

    // Builds the FOuter descriptor by hand. The two-argument MakeProperty overload is used
    // on purpose: a hand-built descriptor carries no source tokens, which is what the
    // code-generation refusal check relies on.
    FTypeInfo MakeOuter(const char* ModuleName)
    {
        FTypeInfo Info;
        Info.Name = QualifiedTypeName<ReflectionTest::FOuter>();
        Info.OwningModule = ModuleName;
        Info.Kind = ETypeKind::Struct;
        Info.Size = sizeof(ReflectionTest::FOuter);
        Info.Alignment = alignof(ReflectionTest::FOuter);
        Info.Operations = TTypeOperationsFor<ReflectionTest::FOuter>::Make();
        Info.Metadata = MakeMetadata({
            FMetadataEntry{FString("Config"), FString("Game")},
            FMetadataEntry{FString("Transient"), FString()}
        });

        Info.Properties.Add(WithMetadata(
            MakeProperty<ReflectionTest::FOuter, &ReflectionTest::FOuter::Count>("Count"),
            MakeMetadata({ FMetadataEntry{FString("Editable"), FString()} })));
        Info.Properties.Add(MakeProperty<ReflectionTest::FOuter, &ReflectionTest::FOuter::Inner>("Inner"));
        Info.Properties.Add(MakeProperty<ReflectionTest::FOuter, &ReflectionTest::FOuter::Scale>("Scale"));
        Info.Properties.Add(MakeProperty<ReflectionTest::FOuter, &ReflectionTest::FOuter::ReadOnly>("ReadOnly"));
        Info.Properties.Add(MakeProperty<ReflectionTest::FOuter, &ReflectionTest::FOuter::Color>("Color"));
        return Info;
    }
}

// The suite runs inside StartupModule(), where Verify is the module's VerifyCheck. The
// macro keeps the expression text and the source line, so a failure points at the check
// without naming all of them by hand.
#define REFLECT_STRINGIFY_IMPL(Value) #Value
#define REFLECT_STRINGIFY(Value) REFLECT_STRINGIFY_IMPL(Value)
#define REFLECT_CHECK(Expression) \
    Verify((Expression), #Expression, "ReflectionTests.cpp:" REFLECT_STRINGIFY(__LINE__))

void RunReflectionTests(FReflectionVerifyCheck Verify)
{
    using namespace ReflectionTest;

    FReflectionRegistry& Registry = FReflectionRegistry::Get();

    // ---- Built-in value types -------------------------------------------------
    const int32_t InitialTypeCount = Registry.GetRegisteredTypeCount();
    REFLECT_CHECK(InitialTypeCount >= 20);

    const FTypeInfo* IntType = Registry.FindType<int>();
    REFLECT_CHECK(IntType != nullptr);
    REFLECT_CHECK(IntType->Size == sizeof(int));
    REFLECT_CHECK(IntType->Alignment == alignof(int));
    REFLECT_CHECK(IntType->Kind == ETypeKind::Primitive);
    REFLECT_CHECK(IntType->OwningModule == "Engine_Reflection");
    REFLECT_CHECK(IntType->Path.Contains("/Script/"));
    REFLECT_CHECK(Registry.FindTypeByPath(IntType->Path) == IntType);
    REFLECT_CHECK(Registry.FindTypeByPath(IntType->Path.CStr()) == IntType);
    REFLECT_CHECK(Registry.FindTypeByPath("/Script/DoesNotExist.Type") == nullptr);
    REFLECT_CHECK(Registry.FindTypeByPath(static_cast<const char*>(nullptr)) == nullptr);
    REFLECT_CHECK(IntType->Properties.Num() == 0);
    REFLECT_CHECK(!IntType->OwningModule.IsEmpty());
    REFLECT_CHECK(Registry.FindType("int") == IntType);
    REFLECT_CHECK(Registry.FindType(FString("int")) == IntType);
    REFLECT_CHECK(Registry.FindType<const int&>() == IntType);
    // int64_t is 'long long' on Windows but 'long' on Linux, so it is not the same registered type as
    // 'long long' everywhere. What must hold on every platform is that it resolves at all.
    REFLECT_CHECK(Registry.FindType<int64_t>() != nullptr);
    REFLECT_CHECK(Registry.FindType<int64_t>()->Size == sizeof(int64_t));
    REFLECT_CHECK(Registry.FindType("NotAType") == nullptr);
    REFLECT_CHECK(Registry.FindType(static_cast<const char*>(nullptr)) == nullptr);

    REFLECT_CHECK(IntType->Operations.Construct != nullptr);
    REFLECT_CHECK(IntType->Operations.Destruct != nullptr);
    REFLECT_CHECK(IntType->Operations.Copy != nullptr);
    REFLECT_CHECK(IntType->Operations.Identical != nullptr);

    {
        alignas(int) unsigned char Storage[sizeof(int)];
        IntType->Operations.Construct(Storage);
        const int32_t Seven = 7;
        IntType->Operations.Copy(Storage, &Seven);
        REFLECT_CHECK(IntType->Operations.Identical(Storage, &Seven));
        const int32_t Eight = 8;
        REFLECT_CHECK(!IntType->Operations.Identical(Storage, &Eight));
        IntType->Operations.Destruct(Storage);
    }

    const FTypeInfo* StringType = Registry.FindType<FString>();
    REFLECT_CHECK(StringType != nullptr);
    REFLECT_CHECK(StringType->Kind == ETypeKind::Struct);
    REFLECT_CHECK(StringType->Size == sizeof(FString));
    REFLECT_CHECK(StringType->Operations.Copy != nullptr);
    REFLECT_CHECK(StringType->Operations.Identical != nullptr);

    // ---- A struct registered before the types of its members -------------------
    const int32_t UnresolvedBefore = Registry.CountUnresolvedProperties();

    REFLECT_CHECK(Registry.RegisterType(MakeOuter("Tests_First")) == ETypeRegistrationResult::Registered);
    REFLECT_CHECK(Registry.GetRegisteredTypeCount() == InitialTypeCount + 1);

    const FTypeInfo* Outer = Registry.FindType<FOuter>();
    REFLECT_CHECK(Outer != nullptr);
    REFLECT_CHECK(Outer->Name == QualifiedTypeName<FOuter>());
    REFLECT_CHECK(Outer->OwningModule == "Tests_First");
    REFLECT_CHECK(Outer->Metadata.Has("Transient"));
    const FString* OuterConfig = Outer->Metadata.Find("Config");
    REFLECT_CHECK(OuterConfig != nullptr && *OuterConfig == "Game");
    const FPropertyInfo* CountProperty = Outer->FindProperty("Count");
    REFLECT_CHECK(CountProperty != nullptr && CountProperty->Metadata.Has("Editable"));
    REFLECT_CHECK(Outer->Path == "/Script/Tests_First.ReflectionTest.FOuter");
    REFLECT_CHECK(Registry.FindTypeByPath(Outer->Path) == Outer);
    REFLECT_CHECK(Outer->Kind == ETypeKind::Struct);
    REFLECT_CHECK(Outer->Size == sizeof(FOuter));
    REFLECT_CHECK(Outer->Alignment == alignof(FOuter));
    REFLECT_CHECK(Outer->Properties.Num() == 5);
    REFLECT_CHECK(Outer->Operations.Construct != nullptr);
    REFLECT_CHECK(Outer->Operations.Destruct != nullptr);
    REFLECT_CHECK(Outer->Operations.Copy == nullptr);       // const member: not assignable
    REFLECT_CHECK(Outer->Operations.Identical == nullptr);  // no operator==

    // Members of already-registered types resolve immediately; Inner and Color do not.
    REFLECT_CHECK(Outer->FindProperty("Count") != nullptr);
    REFLECT_CHECK(Outer->FindProperty("Count")->Type == Registry.FindType<int>());
    REFLECT_CHECK(Outer->FindProperty("Scale")->Type == Registry.FindType<float>());
    REFLECT_CHECK(Outer->FindProperty("Inner")->Type == nullptr);
    REFLECT_CHECK(Outer->FindProperty("Color")->Type == nullptr);
    REFLECT_CHECK(Registry.CountUnresolvedProperties() == UnresolvedBefore + 2);

    REFLECT_CHECK(Outer->FindProperty("ReadOnly")->IsReadOnly());
    REFLECT_CHECK(Outer->FindProperty("ReadOnly")->GetMutable == nullptr);
    REFLECT_CHECK(Outer->FindProperty("Count")->IsReadOnly() == false);
    REFLECT_CHECK(Outer->FindProperty("Missing") == nullptr);

    // ---- Later registrations resolve earlier properties ------------------------
    REFLECT_CHECK(Registry.RegisterType<FInner>("Tests_First", ETypeKind::Struct) == ETypeRegistrationResult::Registered);
    REFLECT_CHECK(Outer->FindProperty("Inner")->Type == Registry.FindType<FInner>());
    REFLECT_CHECK(Registry.CountUnresolvedProperties() == UnresolvedBefore + 1);

    REFLECT_CHECK(Registry.RegisterType<EColor>("Tests_First", ETypeKind::Enum) == ETypeRegistrationResult::Registered);
    const FTypeInfo* ColorType = Registry.FindType<EColor>();
    REFLECT_CHECK(ColorType != nullptr);
    REFLECT_CHECK(ColorType->Kind == ETypeKind::Enum);
    REFLECT_CHECK(ColorType->Size == sizeof(EColor));
    REFLECT_CHECK(Outer->FindProperty("Color")->Type == ColorType);
    REFLECT_CHECK(Registry.CountUnresolvedProperties() == UnresolvedBefore);

    // The descriptor pointer stayed valid across every insertion above.
    REFLECT_CHECK(Registry.FindType<FOuter>() == Outer);

    // ---- Accessors reached through the metadata -------------------------------
    {
        FOuter Value;

        const FPropertyInfo* CountProperty = Outer->FindProperty("Count");
        REFLECT_CHECK(CountProperty != nullptr && !CountProperty->IsReadOnly());
        *static_cast<int32_t*>(CountProperty->GetMutable(&Value)) = 42;
        REFLECT_CHECK(Value.Count == 42);
        REFLECT_CHECK(*static_cast<const int32_t*>(CountProperty->GetConst(&Value)) == 42);

        const FPropertyInfo* InnerProperty = Outer->FindProperty("Inner");
        REFLECT_CHECK(InnerProperty != nullptr);
        static_cast<FInner*>(InnerProperty->GetMutable(&Value))->Value = 9;
        REFLECT_CHECK(Value.Inner.Value == 9);

        const FPropertyInfo* ReadOnlyProperty = Outer->FindProperty("ReadOnly");
        REFLECT_CHECK(ReadOnlyProperty != nullptr && ReadOnlyProperty->IsReadOnly());
        REFLECT_CHECK(*static_cast<const int32_t*>(ReadOnlyProperty->GetConst(&Value)) == 7);

        const FPropertyInfo* ColorProperty = Outer->FindProperty("Color");
        REFLECT_CHECK(ColorProperty != nullptr);
        *static_cast<EColor*>(ColorProperty->GetMutable(&Value)) = EColor::Blue;
        REFLECT_CHECK(Value.Color == EColor::Blue);
    }

    // ---- Duplicate registration from another module ---------------------------
    const int32_t CountWithOuter = Registry.GetRegisteredTypeCount();
    REFLECT_CHECK(Registry.RegisterType(MakeOuter("Tests_Second")) == ETypeRegistrationResult::AlreadyRegistered);
    REFLECT_CHECK(Registry.GetRegisteredTypeCount() == CountWithOuter);
    REFLECT_CHECK(Registry.FindType<FOuter>() == Outer);
    REFLECT_CHECK(Outer->OwningModule == "Tests_First");

    // ---- Conflicting descriptors are rejected, not merged ----------------------
    {
        FTypeInfo WrongLayout = MakeOuter("Tests_Second");
        WrongLayout.Size += 4;
        REFLECT_CHECK(Registry.RegisterType(WrongLayout) == ETypeRegistrationResult::Failed);
        REFLECT_CHECK(Registry.FindType<FOuter>()->Size == sizeof(FOuter));

        FTypeInfo WrongKind = MakeOuter("Tests_Second");
        WrongKind.Kind = ETypeKind::Class;
        REFLECT_CHECK(Registry.RegisterType(WrongKind) == ETypeRegistrationResult::Failed);

        FTypeInfo WrongPropertyName = MakeOuter("Tests_Second");
        WrongPropertyName.Properties[0].Name = "Renamed";
        REFLECT_CHECK(Registry.RegisterType(WrongPropertyName) == ETypeRegistrationResult::Failed);

        FTypeInfo WrongPropertyType = MakeOuter("Tests_Second");
        WrongPropertyType.Properties[1].TypeName = QualifiedTypeName<float>();
        REFLECT_CHECK(Registry.RegisterType(WrongPropertyType) == ETypeRegistrationResult::Failed);

        FTypeInfo WrongReadOnly = MakeOuter("Tests_Second");
        WrongReadOnly.Properties[0].GetMutable = nullptr;
        REFLECT_CHECK(Registry.RegisterType(WrongReadOnly) == ETypeRegistrationResult::Failed);

        FTypeInfo MissingProperty = MakeOuter("Tests_Second");
        MissingProperty.Properties.RemoveAt(4);
        REFLECT_CHECK(Registry.RegisterType(MissingProperty) == ETypeRegistrationResult::Failed);

        // None of the failures disturbed the registered descriptor.
        REFLECT_CHECK(Outer->Properties.Num() == 5);
        REFLECT_CHECK(Outer->FindProperty("Count")->Name == "Count");
        REFLECT_CHECK(Outer->FindProperty("Inner")->Type == Registry.FindType<FInner>());
    }

    // ---- Invalid descriptors ---------------------------------------------------
    {
        FTypeInfo Nameless = MakeOuter("Tests_Bad");
        Nameless.Name.Empty();
        REFLECT_CHECK(Registry.RegisterType(Nameless) == ETypeRegistrationResult::Failed);

        FTypeInfo Unowned = MakeOuter("");
        REFLECT_CHECK(Registry.RegisterType(Unowned) == ETypeRegistrationResult::Failed);

        FTypeInfo NoStorage = MakeOuter("Tests_Bad");
        NoStorage.Size = 0;
        REFLECT_CHECK(Registry.RegisterType(NoStorage) == ETypeRegistrationResult::Failed);

        FTypeInfo NoAlignment = MakeOuter("Tests_Bad");
        NoAlignment.Alignment = 0;
        REFLECT_CHECK(Registry.RegisterType(NoAlignment) == ETypeRegistrationResult::Failed);
        // The reference flag and its accessor are one fact: neither half may arrive alone.
        FTypeInfo HalfReference = MakeOuter("Tests_Bad");
        HalfReference.Properties[0].Reference = EPropertyReference::EngineObject;
        REFLECT_CHECK(Registry.RegisterType(HalfReference) == ETypeRegistrationResult::Failed);

        FTypeInfo StrayAccessor = MakeOuter("Tests_Bad");
        StrayAccessor.Properties[0].ResolveReference = &ReturnNullEngineReference;
        REFLECT_CHECK(Registry.RegisterType(StrayAccessor) == ETypeRegistrationResult::Failed);

        REFLECT_CHECK(Registry.GetRegisteredTypeCount() == CountWithOuter);
    }

    // ---- Unregistration honours property references ----------------------------
    // FOuter's Inner property holds a pointer to FInner's metadata, so FInner cannot
    // leave while FOuter is still registered.
    REFLECT_CHECK(!Registry.UnregisterType<FInner>("Tests_First"));
    REFLECT_CHECK(Registry.FindType<FInner>() != nullptr);
    REFLECT_CHECK(Registry.FindType<FOuter>() != nullptr);

    // A module that does not own the type cannot remove it.
    REFLECT_CHECK(Registry.UnregisterType<FOuter>("Tests_Other"));
    REFLECT_CHECK(Registry.FindType<FOuter>() != nullptr);

    REFLECT_CHECK(Registry.UnregisterType<FOuter>("Tests_First"));
    REFLECT_CHECK(Registry.FindType<FOuter>() == nullptr);
    REFLECT_CHECK(Registry.FindType<FInner>() != nullptr);

    REFLECT_CHECK(Registry.UnregisterType<FInner>("Tests_First"));
    REFLECT_CHECK(Registry.FindType<FInner>() == nullptr);

    REFLECT_CHECK(Registry.UnregisterType<EColor>("Tests_First"));
    REFLECT_CHECK(Registry.FindType<EColor>() == nullptr);

    // Unregistering something already gone reports success so a retried pass can finish.
    REFLECT_CHECK(Registry.UnregisterType<FOuter>("Tests_First"));
    REFLECT_CHECK(Registry.UnregisterType(static_cast<const char*>(nullptr), "Tests_First"));
    REFLECT_CHECK(Registry.GetRegisteredTypeCount() == InitialTypeCount);
    REFLECT_CHECK(Registry.CountUnresolvedProperties() == UnresolvedBefore);

    // ---- Module unregistration retries until nothing is left -------------------
    {
        // Register the referrer first, then the type it refers to, so a single pass in
        // map order cannot remove the whole chain. Every level uses its real qualified
        // name, so the property references actually resolve.
        FTypeInfo TopInfo;
        TopInfo.Name = QualifiedTypeName<FTop>();
        TopInfo.OwningModule = "Tests_Chain";
        TopInfo.Kind = ETypeKind::Struct;
        TopInfo.Size = sizeof(FTop);
        TopInfo.Alignment = alignof(FTop);
        TopInfo.Operations = TTypeOperationsFor<FTop>::Make();
        TopInfo.Properties.Add(MakeProperty<FTop, &FTop::Middle>("Middle"));
        REFLECT_CHECK(Registry.RegisterType(TopInfo) == ETypeRegistrationResult::Registered);

        FTypeInfo MiddleInfo;
        MiddleInfo.Name = QualifiedTypeName<FMiddle>();
        MiddleInfo.OwningModule = "Tests_Chain";
        MiddleInfo.Kind = ETypeKind::Struct;
        MiddleInfo.Size = sizeof(FMiddle);
        MiddleInfo.Alignment = alignof(FMiddle);
        MiddleInfo.Operations = TTypeOperationsFor<FMiddle>::Make();
        MiddleInfo.Properties.Add(MakeProperty<FMiddle, &FMiddle::Inner>("Inner"));
        REFLECT_CHECK(Registry.RegisterType(MiddleInfo) == ETypeRegistrationResult::Registered);

        REFLECT_CHECK(Registry.RegisterType<FInner>("Tests_Chain", ETypeKind::Struct) == ETypeRegistrationResult::Registered);

        const FTypeInfo* Top = Registry.FindType<FTop>();
        REFLECT_CHECK(Top != nullptr);
        REFLECT_CHECK(Top->FindProperty("Middle")->Type == Registry.FindType<FMiddle>());
        REFLECT_CHECK(Registry.FindType<FMiddle>()->FindProperty("Inner")->Type == Registry.FindType<FInner>());

        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests_Chain"));
        REFLECT_CHECK(Registry.FindType<FTop>() == nullptr);
        REFLECT_CHECK(Registry.FindType<FMiddle>() == nullptr);
        REFLECT_CHECK(Registry.FindType<FInner>() == nullptr);
    }

    // ---- A module cannot drop a type another module still refers to -------------
    {
        REFLECT_CHECK(Registry.RegisterType<FInner>("Tests_Owner", ETypeKind::Struct) == ETypeRegistrationResult::Registered);

        FTypeInfo HolderInfo;
        HolderInfo.Name = QualifiedTypeName<FHolder>();
        HolderInfo.OwningModule = "Tests_Dependent";
        HolderInfo.Kind = ETypeKind::Struct;
        HolderInfo.Size = sizeof(FHolder);
        HolderInfo.Alignment = alignof(FHolder);
        HolderInfo.Operations = TTypeOperationsFor<FHolder>::Make();
        HolderInfo.Properties.Add(MakeProperty<FHolder, &FHolder::Inner>("Inner"));
        REFLECT_CHECK(Registry.RegisterType(HolderInfo) == ETypeRegistrationResult::Registered);

        REFLECT_CHECK(Registry.FindType<FHolder>()->FindProperty("Inner")->Type == Registry.FindType<FInner>());

        REFLECT_CHECK(!Registry.UnregisterModuleTypes("Tests_Owner"));
        REFLECT_CHECK(Registry.FindType<FInner>() != nullptr);

        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests_Dependent"));
        REFLECT_CHECK(Registry.FindType<FHolder>() == nullptr);

        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests_Owner"));
        REFLECT_CHECK(Registry.FindType<FInner>() == nullptr);
    }

    // ---- Foreign module unregistration leaves everything alone -----------------
    {
        REFLECT_CHECK(Registry.RegisterType<FInner>("Tests_Keep", ETypeKind::Struct) == ETypeRegistrationResult::Registered);
        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests_Other"));
        REFLECT_CHECK(Registry.FindType<FInner>() != nullptr);
        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests_Keep"));
        REFLECT_CHECK(Registry.FindType<FInner>() == nullptr);
    }
    
     // ---- A refused module teardown removes nothing -----------------------------
    {
        // Two types owned by one module. FAtomicFree has no external referrer and could be
        // removed on its own; FAtomicPinned is held by a property of another module's type.
        // A teardown that removes the free one and then reports failure leaves the module
        // half unregistered while its library stays loaded, so the registry must refuse
        // before it erases anything.
        FTypeInfo FreeInfo;
        FreeInfo.Name = QualifiedTypeName<FAtomicFree>();
        FreeInfo.OwningModule = "Tests.Atomic";
        FreeInfo.Kind = ETypeKind::Struct;
        FreeInfo.Size = sizeof(FAtomicFree);
        FreeInfo.Alignment = alignof(FAtomicFree);
        FreeInfo.Operations = TTypeOperationsFor<FAtomicFree>::Make();
        REFLECT_CHECK(Registry.RegisterType(FreeInfo) == ETypeRegistrationResult::Registered);
        REFLECT_CHECK(
            Registry.FindTypeByPath("/Script/Tests%2EAtomic.ReflectionTest.FAtomicFree") ==
            Registry.FindType<FAtomicFree>()
        );

        FTypeInfo PinnedInfo;
        PinnedInfo.Name = QualifiedTypeName<FAtomicPinned>();
        PinnedInfo.OwningModule = "Tests.Atomic";
        PinnedInfo.Kind = ETypeKind::Struct;
        PinnedInfo.Size = sizeof(FAtomicPinned);
        PinnedInfo.Alignment = alignof(FAtomicPinned);
        PinnedInfo.Operations = TTypeOperationsFor<FAtomicPinned>::Make();
        REFLECT_CHECK(Registry.RegisterType(PinnedInfo) == ETypeRegistrationResult::Registered);

        FTypeInfo PinInfo;
        PinInfo.Name = QualifiedTypeName<FAtomicPinHolder>();
        PinInfo.OwningModule = "Tests_AtomicPin";
        PinInfo.Kind = ETypeKind::Struct;
        PinInfo.Size = sizeof(FAtomicPinHolder);
        PinInfo.Alignment = alignof(FAtomicPinHolder);
        PinInfo.Operations = TTypeOperationsFor<FAtomicPinHolder>::Make();
        PinInfo.Properties.Add(MakeProperty<FAtomicPinHolder, &FAtomicPinHolder::Pinned>("Pinned"));
        REFLECT_CHECK(Registry.RegisterType(PinInfo) == ETypeRegistrationResult::Registered);

        // The preflight is the strongest statement: it says the whole module can go.
        REFLECT_CHECK(!Registry.CanUnregisterModuleTypes("Tests.Atomic"));
        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests.Atomic") == false);
        REFLECT_CHECK(Registry.FindType<FAtomicFree>() != nullptr);
        REFLECT_CHECK(Registry.FindType<FAtomicPinned>() != nullptr);
        REFLECT_CHECK(Registry.FindType<FAtomicPinned>()->Size == sizeof(FAtomicPinned));
        REFLECT_CHECK(Registry.GetRegisteredTypeCount() == InitialTypeCount + 3);
        
        // Once the referring module is gone, the preflight and the commit agree.
        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests_AtomicPin"));
        REFLECT_CHECK(Registry.CanUnregisterModuleTypes("Tests.Atomic"));
        REFLECT_CHECK(Registry.UnregisterModuleTypes("Tests.Atomic"));
        REFLECT_CHECK(Registry.FindType<FAtomicFree>() == nullptr);
        REFLECT_CHECK(Registry.FindType<FAtomicPinned>() == nullptr);
        REFLECT_CHECK(Registry.FindTypeByPath("/Script/Tests%2EAtomic.ReflectionTest.FAtomicFree") == nullptr);
        REFLECT_CHECK(Registry.FindTypeByPath("/Script/Tests%2EAtomic.ReflectionTest.FAtomicPinned") == nullptr);
        REFLECT_CHECK(Registry.GetRegisteredTypeCount() == InitialTypeCount);
    }


    // ---- Developer-facing registration through the macros ----------------------
    RREFLECT_TYPE_WITH_PROPERTIES(
        ReflectionTest::FPlayerData,
        "Tests_Tests",
        ETypeKind::Struct,
        RREFLECT_PROPERTY(ReflectionTest::FPlayerData, Health, "Health"),
        RREFLECT_PROPERTY(ReflectionTest::FPlayerData, Name, "Name")
    );

    {
        const FTypeInfo* PlayerType = Registry.FindType<FPlayerData>();
        REFLECT_CHECK(PlayerType != nullptr);
        REFLECT_CHECK(PlayerType->Kind == ETypeKind::Struct);
        REFLECT_CHECK(PlayerType->Path == "/Script/Tests::Tests.ReflectionTest.FPlayerData");
        REFLECT_CHECK(Registry.FindTypeByPath("/Script/Tests::Tests.ReflectionTest.FPlayerData") == PlayerType);
        REFLECT_CHECK(PlayerType->Size == sizeof(FPlayerData));
        REFLECT_CHECK(PlayerType->Alignment == alignof(FPlayerData));
        REFLECT_CHECK(PlayerType->Properties.Num() == 2);
        REFLECT_CHECK(PlayerType->FindProperty("Health")->Type == Registry.FindType<int>());
        REFLECT_CHECK(PlayerType->FindProperty("Name")->Type == Registry.FindType<FString>());
        REFLECT_CHECK(PlayerType->FindProperty("Health")->GetMutable != nullptr);
        REFLECT_CHECK(PlayerType->FindProperty("Name")->GetMutable != nullptr);

        FPlayerData Player;
        *static_cast<int32_t*>(PlayerType->FindProperty("Health")->GetMutable(&Player)) = 25;
        REFLECT_CHECK(Player.Health == 25);
        static_cast<FString*>(PlayerType->FindProperty("Name")->GetMutable(&Player))->Append("Ada");
        REFLECT_CHECK(Player.Name.Len() > 0);

        const FString Description = ReflectionInspection::Describe(*PlayerType);
        REFLECT_CHECK(Description.Contains("ReflectionTest::FPlayerData"));
        REFLECT_CHECK(Description.Contains("Health"));
        REFLECT_CHECK(Description.Contains("Name"));
        REFLECT_CHECK(Description.Contains("read-only false"));
    }

    // ---- Reflected value serialization ----------------------------------------
    RREFLECT_TYPE_WITH_KIND(ReflectionTest::EDefaultMode, "Tests_Tests", ETypeKind::Enum);
    RREFLECT_TYPE_WITH_KIND(ReflectionTest::EUnsignedQuality, "Tests_Tests", ETypeKind::Enum);
    RREFLECT_TYPE_WITH_KIND(ReflectionTest::ESignedOffset, "Tests_Tests", ETypeKind::Enum);

    const FTypeInfo* DefaultModeType = Registry.FindType<EDefaultMode>();
    const FTypeInfo* UnsignedQualityType = Registry.FindType<EUnsignedQuality>();
    const FTypeInfo* SignedOffsetType = Registry.FindType<ESignedOffset>();
    REFLECT_CHECK(DefaultModeType && DefaultModeType->EnumUnderlyingTypeName == QualifiedTypeName<int>());
    REFLECT_CHECK(UnsignedQualityType && UnsignedQualityType->EnumUnderlyingTypeName == QualifiedTypeName<uint8_t>());
    REFLECT_CHECK(SignedOffsetType && SignedOffsetType->EnumUnderlyingTypeName == QualifiedTypeName<int16_t>());
    REFLECT_CHECK(DefaultModeType->EnumUnderlyingSize == sizeof(int));
    REFLECT_CHECK(UnsignedQualityType->EnumUnderlyingSize == sizeof(uint8_t));
    REFLECT_CHECK(SignedOffsetType->EnumUnderlyingSize == sizeof(int16_t));
    REFLECT_CHECK(SignedOffsetType->bEnumUnderlyingSigned);

    RREFLECT_TYPE_WITH_PROPERTIES(
        ReflectionTest::FSerializableNested,
        "Tests_Tests",
        ETypeKind::Struct,
        RREFLECT_PROPERTY(ReflectionTest::FSerializableNested, Exposure, "Exposure"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableNested, Seed, "Seed")
    );

    RREFLECT_TYPE_WITH_PROPERTIES(
        ReflectionTest::FMapOnly,
        "Tests_Tests",
        ETypeKind::Struct,
        RREFLECT_PROPERTY(ReflectionTest::FMapOnly, Values, "Values")
    );

    RREFLECT_TYPE_WITH_PROPERTIES(
        ReflectionTest::FSerializableRoot,
        "Tests_Tests",
        ETypeKind::Struct,
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Nested, "Nested"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Label, "Label"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, bEnabled, "bEnabled"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Mode, "Mode"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Quality, "Quality"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Offset, "Offset"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Values, "Values"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, History, "History"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Offsets, "Offsets"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, EmptyValues, "EmptyValues"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Scores, "Scores"),
        RREFLECT_PROPERTY(ReflectionTest::FSerializableRoot, Records, "Records")
    );

    {
        const FTypeInfo* RootType = Registry.FindType<FSerializableRoot>();
        REFLECT_CHECK(RootType != nullptr);
        REFLECT_CHECK(RootType->FindProperty("Values")->Array.ElementType == Registry.FindType<int32_t>());
        REFLECT_CHECK(RootType->FindProperty("History")->Array.ElementType == Registry.FindType<FSerializableNested>());
        REFLECT_CHECK(RootType->FindProperty("Offsets")->Array.ElementType == Registry.FindType<ESignedOffset>());
        REFLECT_CHECK(RootType->FindProperty("Scores")->Map.KeyType == Registry.FindType<FString>());
        REFLECT_CHECK(RootType->FindProperty("Scores")->Map.ValueType == Registry.FindType<int32_t>());
        REFLECT_CHECK(RootType->FindProperty("Records")->Map.KeyType == Registry.FindType<int32_t>());
        REFLECT_CHECK(RootType->FindProperty("Records")->Map.ValueType == Registry.FindType<FSerializableNested>());
        REFLECT_CHECK(ReflectionInspection::Describe(*RootType).Contains("map<"));
    }
    {
        FSerializableRoot Source;
        Source.Nested.Exposure = 2.75f;
        Source.Nested.Seed = 0xA1B2C3D4u;
        Source.Label = FString("reflected save data");
        Source.bEnabled = true;
        Source.Mode = static_cast<EDefaultMode>(123456);
        Source.Quality = static_cast<EUnsignedQuality>(250);
        Source.Offset = static_cast<ESignedOffset>(-1234);
        Source.Values.Add(-17);
        Source.Values.Add(0);
        Source.Values.Add(2048);
        FSerializableNested& FirstHistory = Source.History.Emplace();
        FirstHistory.Exposure = 0.125f;
        FirstHistory.Seed = 0x12345678u;
        // Copy while the reference is valid: the next Emplace() may reallocate History and
        // leave FirstHistory dangling.
        const FSerializableNested FirstRecord = FirstHistory;
        FSerializableNested& SecondHistory = Source.History.Emplace();
        SecondHistory.Exposure = 9.5f;
        SecondHistory.Seed = 0xFEDCBA98u;
        const FSerializableNested SecondRecord = SecondHistory;
        Source.Offsets.Add(ESignedOffset::Negative);
        Source.Offsets.Add(static_cast<ESignedOffset>(-1234));
        Source.Scores.Add(FString("combat"), 12);
        Source.Scores.Add(FString("exploration"), 37);
        Source.Scores.Add(FString("quests"), 5);
        Source.Records.Add(7, FirstRecord);
        Source.Records.Add(42, SecondRecord);

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            REFLECT_CHECK(SerializeReflected(Writer, Source));
            REFLECT_CHECK(!Writer.IsError());
        }

        FSerializableRoot Restored;
        Restored.Nested.Exposure = -1.0f;
        Restored.Nested.Seed = 0;
        Restored.Label = FString("old");
        Restored.bEnabled = false;
        Restored.Mode = EDefaultMode::Idle;
        Restored.Quality = EUnsignedQuality::Low;
        Restored.Offset = ESignedOffset::Negative;
        Restored.Values.Add(999);
        Restored.History.Emplace().Seed = 999;
        Restored.Offsets.Add(ESignedOffset::Positive);
        Restored.EmptyValues.Add(77);
        Restored.Scores.Add(FString("stale"), 999);
        Restored.Records.Add(-1, FSerializableNested{});

        {
            FMemoryReader Reader(Bytes);
            REFLECT_CHECK(SerializeReflected(Reader, Restored));
            REFLECT_CHECK(!Reader.IsError() && Reader.IsAtEnd());
        }

        REFLECT_CHECK(Restored.Nested.Exposure == Source.Nested.Exposure);
        REFLECT_CHECK(Restored.Nested.Seed == Source.Nested.Seed);
        REFLECT_CHECK(Restored.Label == Source.Label);
        REFLECT_CHECK(Restored.bEnabled == Source.bEnabled);
        REFLECT_CHECK(Restored.Mode == Source.Mode);
        REFLECT_CHECK(Restored.Quality == Source.Quality);
        REFLECT_CHECK(Restored.Offset == Source.Offset);
        REFLECT_CHECK(Restored.Values.Num() == 3);
        REFLECT_CHECK(Restored.Values[0] == -17 && Restored.Values[1] == 0 && Restored.Values[2] == 2048);
        REFLECT_CHECK(Restored.History.Num() == 2);
        REFLECT_CHECK(Restored.History[0].Exposure == 0.125f && Restored.History[0].Seed == 0x12345678u);
        REFLECT_CHECK(Restored.History[1].Exposure == 9.5f && Restored.History[1].Seed == 0xFEDCBA98u);
        REFLECT_CHECK(Restored.Offsets.Num() == 2);
        REFLECT_CHECK(Restored.Offsets[0] == ESignedOffset::Negative);
        REFLECT_CHECK(static_cast<int16_t>(Restored.Offsets[1]) == -1234);
        REFLECT_CHECK(Restored.EmptyValues.IsEmpty());
        REFLECT_CHECK(Restored.Scores.Num() == 3);
        REFLECT_CHECK(Restored.Scores.Find(FString("combat")) && *Restored.Scores.Find(FString("combat")) == 12);
        REFLECT_CHECK(Restored.Scores.Find(FString("exploration")) && *Restored.Scores.Find(FString("exploration")) == 37);
        REFLECT_CHECK(Restored.Scores.Find(FString("quests")) && *Restored.Scores.Find(FString("quests")) == 5);
        REFLECT_CHECK(!Restored.Scores.Contains(FString("stale")));
        REFLECT_CHECK(Restored.Records.Num() == 2);
        const FSerializableNested* RestoredRecordA = Restored.Records.Find(7);
        const FSerializableNested* RestoredRecordB = Restored.Records.Find(42);
        REFLECT_CHECK(RestoredRecordA && RestoredRecordA->Exposure == 0.125f && RestoredRecordA->Seed == 0x12345678u);
        REFLECT_CHECK(RestoredRecordB && RestoredRecordB->Exposure == 9.5f && RestoredRecordB->Seed == 0xFEDCBA98u);
        REFLECT_CHECK(!Restored.Records.Contains(-1));

        // Reject excessive element counts before changing the destination array.
        {
            FSerializableRoot Limited;
            Limited.Values.Add(111);
            FMemoryReader Reader(Bytes);
            Reader.SetMaxContainerElements(2);
            REFLECT_CHECK(!SerializeReflected(Reader, Limited));
            REFLECT_CHECK(Reader.IsError());
            REFLECT_CHECK(Limited.Values.Num() == 1 && Limited.Values[0] == 111);
        }

        // Map count limits are checked before the destination map is cleared.
        {
            FMapOnly MapSource;
            MapSource.Values.Add(1, 10);
            MapSource.Values.Add(2, 20);
            MapSource.Values.Add(3, 30);
            TArray<uint8_t> MapBytes;
            FMemoryWriter MapWriter(MapBytes);
            REFLECT_CHECK(SerializeReflected(MapWriter, MapSource));

            FMapOnly MapDestination;
            MapDestination.Values.Add(99, 999);
            FMemoryReader LimitedMapReader(MapBytes);
            LimitedMapReader.SetMaxContainerElements(2);
            REFLECT_CHECK(!SerializeReflected(LimitedMapReader, MapDestination));
            REFLECT_CHECK(LimitedMapReader.IsError());
            REFLECT_CHECK(MapDestination.Values.Num() == 1);
            REFLECT_CHECK(MapDestination.Values.Find(99) && *MapDestination.Values.Find(99) == 999);
        }

        // An empty map replaces a destination that already contains entries.
        {
            FMapOnly EmptyMapSource;
            TArray<uint8_t> EmptyMapBytes;
            FMemoryWriter EmptyMapWriter(EmptyMapBytes);
            REFLECT_CHECK(SerializeReflected(EmptyMapWriter, EmptyMapSource));
            FMapOnly EmptyMapDestination;
            EmptyMapDestination.Values.Add(5, 50);
            FMemoryReader EmptyMapReader(EmptyMapBytes);
            REFLECT_CHECK(SerializeReflected(EmptyMapReader, EmptyMapDestination));
            REFLECT_CHECK(EmptyMapDestination.Values.IsEmpty());
        }

        // Duplicate keys in a malformed archive are rejected rather than overwritten.
        {
            TArray<uint8_t> DuplicateKeyBytes;
            FMemoryWriter DuplicateWriter(DuplicateKeyBytes);
            uint32_t EntryCount = 2;
            int32_t KeyA = 7, ValueA = 70, KeyB = 7, ValueB = 700;
            DuplicateWriter << EntryCount;
            DuplicateWriter << KeyA;
            DuplicateWriter << ValueA;
            DuplicateWriter << KeyB;
            DuplicateWriter << ValueB;

            FMapOnly DuplicateDestination;
            FMemoryReader DuplicateReader(DuplicateKeyBytes);
            REFLECT_CHECK(!SerializeReflected(DuplicateReader, DuplicateDestination));
            REFLECT_CHECK(DuplicateReader.IsError());
            REFLECT_CHECK(DuplicateDestination.Values.Num() == 1);
            REFLECT_CHECK(DuplicateDestination.Values.Find(7) && *DuplicateDestination.Values.Find(7) == 70);
        }

        EUnsignedQuality StandaloneSource = static_cast<EUnsignedQuality>(211);
        TArray<uint8_t> EnumBytes;
        { FMemoryWriter EnumWriter(EnumBytes); REFLECT_CHECK(SerializeReflected(EnumWriter, StandaloneSource)); }
        EUnsignedQuality StandaloneRestored = EUnsignedQuality::Low;
        {
            FMemoryReader EnumReader(EnumBytes);
            REFLECT_CHECK(SerializeReflected(EnumReader, StandaloneRestored));
            REFLECT_CHECK(EnumReader.IsAtEnd() && !EnumReader.IsError());
        }
        REFLECT_CHECK(StandaloneRestored == StandaloneSource);

        const FString EnumDescription = ReflectionInspection::Describe(*SignedOffsetType);
        REFLECT_CHECK(EnumDescription.Contains("underlying short"));
        REFLECT_CHECK(EnumDescription.Contains("signed"));
    }

    // ---- Reference visitation --------------------------------------------------
    {
        FTypeInfo LeafInfo;
        LeafInfo.Name = QualifiedTypeName<FEngineObjectRef>();
        LeafInfo.OwningModule = "Tests_Tests";
        LeafInfo.Kind = ETypeKind::Struct;
        LeafInfo.Size = sizeof(FEngineObjectRef);
        LeafInfo.Alignment = alignof(FEngineObjectRef);
        LeafInfo.Operations = TTypeOperationsFor<FEngineObjectRef>::Make();
        LeafInfo.Properties.Add(RREFLECT_PROPERTY_REF(ReflectionTest::FEngineObjectRef, Object, "Object"));
        REFLECT_CHECK(Registry.RegisterType(LeafInfo) == ETypeRegistrationResult::Registered);
        
        // The reference is a metadata fact: the property carries the flag and the accessor,
        // and has no declared member type to resolve.
        const FPropertyInfo* ObjectReference = Registry.FindType<FEngineObjectRef>()->FindProperty("Object");
        REFLECT_CHECK(ObjectReference != nullptr);
        REFLECT_CHECK(ObjectReference->Reference == EPropertyReference::EngineObject);
        REFLECT_CHECK(ObjectReference->ResolveReference != nullptr);
        REFLECT_CHECK(ObjectReference->Type == nullptr);
        REFLECT_CHECK(Registry.CountUnresolvedProperties() == UnresolvedBefore);

        FTypeInfo VisitableInfo;
        VisitableInfo.Name = QualifiedTypeName<FVisitable>();
        VisitableInfo.OwningModule = "Tests_Tests";
        VisitableInfo.Kind = ETypeKind::Struct;
        VisitableInfo.Size = sizeof(FVisitable);
        VisitableInfo.Alignment = alignof(FVisitable);
        VisitableInfo.Operations = TTypeOperationsFor<FVisitable>::Make();
        VisitableInfo.Properties.Add(MakeProperty<FVisitable, &FVisitable::EngineRef>("EngineRef"));
        REFLECT_CHECK(Registry.RegisterType(VisitableInfo) == ETypeRegistrationResult::Registered);

        FTypeInfo VisitableTreeInfo;
        VisitableTreeInfo.Name = QualifiedTypeName<FVisitableTree>();
        VisitableTreeInfo.OwningModule = "Tests_Tests";
        VisitableTreeInfo.Kind = ETypeKind::Struct;
        VisitableTreeInfo.Size = sizeof(FVisitableTree);
        VisitableTreeInfo.Alignment = alignof(FVisitableTree);
        VisitableTreeInfo.Operations = TTypeOperationsFor<FVisitableTree>::Make();
        VisitableTreeInfo.Properties.Add(MakeProperty<FVisitableTree, &FVisitableTree::Child>("Child"));
        VisitableTreeInfo.Properties.Add(MakeProperty<FVisitableTree, &FVisitableTree::Children>("Children"));
        VisitableTreeInfo.Properties.Add(MakeProperty<FVisitableTree, &FVisitableTree::NamedChildren>("NamedChildren"));
        REFLECT_CHECK(Registry.RegisterType(VisitableTreeInfo) == ETypeRegistrationResult::Registered);

        FTypeInfo VisitableKeyInfo;
        VisitableKeyInfo.Name = QualifiedTypeName<FVisitableKey>();
        VisitableKeyInfo.OwningModule = "Tests_Tests";
        VisitableKeyInfo.Kind = ETypeKind::Struct;
        VisitableKeyInfo.Size = sizeof(FVisitableKey);
        VisitableKeyInfo.Alignment = alignof(FVisitableKey);
        VisitableKeyInfo.Operations = TTypeOperationsFor<FVisitableKey>::Make();
        VisitableKeyInfo.Properties.Add(MakeProperty<FVisitableKey, &FVisitableKey::EngineRef>("EngineRef"));
        VisitableKeyInfo.Properties.Add(MakeProperty<FVisitableKey, &FVisitableKey::Id>("Id"));
        REFLECT_CHECK(Registry.RegisterType(VisitableKeyInfo) == ETypeRegistrationResult::Registered);

        FTypeInfo VisitableKeyedTreeInfo;
        VisitableKeyedTreeInfo.Name = QualifiedTypeName<FVisitableKeyedTree>();
        VisitableKeyedTreeInfo.OwningModule = "Tests_Tests";
        VisitableKeyedTreeInfo.Kind = ETypeKind::Struct;
        VisitableKeyedTreeInfo.Size = sizeof(FVisitableKeyedTree);
        VisitableKeyedTreeInfo.Alignment = alignof(FVisitableKeyedTree);
        VisitableKeyedTreeInfo.Operations = TTypeOperationsFor<FVisitableKeyedTree>::Make();
        VisitableKeyedTreeInfo.Properties.Add(
            MakeProperty<FVisitableKeyedTree, &FVisitableKeyedTree::Entries>("Entries"));
        REFLECT_CHECK(Registry.RegisterType(VisitableKeyedTreeInfo) == ETypeRegistrationResult::Registered);

        FEngineObjectRef EngineRef;
        FVisitable Visitable;
        Visitable.EngineRef = EngineRef;
        int32_t Visited = ObjectVisitation::VisitEngineReferences(*Registry.FindType<FVisitable>(), &Visitable, &CountEngineReference);
        REFLECT_CHECK(Visited == 1);
        REFLECT_CHECK(GVisitorCalls == 1);
        GVisitorCalls = 0;

        // The handle overload keeps the module containing the generated property accessor
        // loaded for the whole traversal, rather than relying on a raw metadata pointer.
        FTypeInfoHandle VisitableHandle = Registry.FindTypeHandle<FVisitable>();
        REFLECT_CHECK(VisitableHandle.IsValid());
        Visited = ObjectVisitation::VisitEngineReferences(
            VisitableHandle, &Visitable, &CountEngineReference);
        REFLECT_CHECK(Visited == 1);
        REFLECT_CHECK(GVisitorCalls == 1);
        GVisitorCalls = 0;
        VisitableHandle.Reset();

        FVisitableTree Tree;
        Tree.Child = FVisitable{};
        Tree.Children.Emplace();
        Tree.Children.Emplace();
        Tree.NamedChildren.Add(10, FVisitable{});
        Tree.NamedChildren.Add(20, FVisitable{});
        Visited = ObjectVisitation::VisitEngineReferences(*Registry.FindType<FVisitableTree>(), &Tree, &CountEngineReference);
        REFLECT_CHECK(Visited == 5);
        REFLECT_CHECK(GVisitorCalls == 5);
        GVisitorCalls = 0;

        // Both the structured key and the value carry a reference. Two entries therefore
        // contribute four visits; visiting only values would report two.
        FVisitableKeyedTree KeyedTree;
        KeyedTree.Entries.Add(FVisitableKey{ FEngineObjectRef{}, 1 }, FVisitable{});
        KeyedTree.Entries.Add(FVisitableKey{ FEngineObjectRef{}, 2 }, FVisitable{});
        Visited = ObjectVisitation::VisitEngineReferences(*Registry.FindType<FVisitableKeyedTree>(), &KeyedTree, &CountEngineReference);
        REFLECT_CHECK(Visited == 4);
        REFLECT_CHECK(GVisitorCalls == 4);
        GVisitorCalls = 0;

        // A null visitor still counts references; it just cannot observe them.
        Visited = ObjectVisitation::VisitEngineReferences(*Registry.FindType<FVisitable>(), &Visitable, nullptr);
        REFLECT_CHECK(Visited == 1);

        // Shared handles are explicit lifetime pins, independent of the Outer tree.
        // Direct members, arrays and map values all participate in reference visitation.
        FTypeInfo SharedReferenceContainersInfo;
        SharedReferenceContainersInfo.Name = QualifiedTypeName<FSharedReferenceContainers>();
        SharedReferenceContainersInfo.OwningModule = "Tests_Tests";
        SharedReferenceContainersInfo.Kind = ETypeKind::Struct;
        SharedReferenceContainersInfo.Size = sizeof(FSharedReferenceContainers);
        SharedReferenceContainersInfo.Alignment = alignof(FSharedReferenceContainers);
        SharedReferenceContainersInfo.Operations = TTypeOperationsFor<FSharedReferenceContainers>::Make();
        SharedReferenceContainersInfo.Properties.Add(
            RREFLECT_PROPERTY_REF(FSharedReferenceContainers, Single, "Single"));
        SharedReferenceContainersInfo.Properties.Add(
            MakeProperty<FSharedReferenceContainers, &FSharedReferenceContainers::Array>("Array"));
        SharedReferenceContainersInfo.Properties.Add(
            MakeProperty<FSharedReferenceContainers, &FSharedReferenceContainers::Map>("Map"));
        REFLECT_CHECK(Registry.RegisterType(SharedReferenceContainersInfo) == ETypeRegistrationResult::Registered);
        REFLECT_CHECK(Registry.CountUnresolvedProperties() == UnresolvedBefore);

        RObject* Owner = NewObject<RObject>();
        RObject* Target = NewObject<RObject>(Owner);
        REFLECT_CHECK(Owner != nullptr && Target != nullptr);
        const uint64_t TargetID = Target->GetUniqueID();
        REFLECT_CHECK(FObjectRegistry::Get().FindUniqueID(Target) == TargetID);
        TWeakObjectPtr<RObject> WeakTarget(Target);
        FSharedReferenceContainers SharedReferences;
        SharedReferences.Single = Target;
        SharedReferences.Array.Add(TSharedObjectPtr<RObject>(Target));
        SharedReferences.Map.Add(7, TSharedObjectPtr<RObject>(Target));
        GVisitorCalls = 0;
        Visited = ObjectVisitation::VisitEngineReferences(
            *Registry.FindType<FSharedReferenceContainers>(), &SharedReferences, &CountEngineReference);
        REFLECT_CHECK(Visited == 3);
        REFLECT_CHECK(GVisitorCalls == 3);

        // Destroying the Outer destroys its unpinned children, but this child is detached
        // and kept alive until every shared handle in the reflected values is released.
        Destroy(Owner);
        REFLECT_CHECK(SharedReferences.Single.IsValid());
        REFLECT_CHECK(FObjectRegistry::Get().FindUniqueID(Target) == TargetID);

        // A weak handle may observe a pending-destroy address but is already invalid;
        // a new shared handle cannot extend lifetime after destruction was requested.
        TWeakObjectPtr<RObject> WeakPending(Target);
        TSharedObjectPtr<RObject> RefusedShared(Target);
        REFLECT_CHECK(WeakPending.GetUniqueID() == TargetID && !WeakPending.IsValid());
        REFLECT_CHECK(RefusedShared.IsNull());
        REFLECT_CHECK(!WeakTarget.IsValid());
        REFLECT_CHECK(FObjectRegistry::Get().FindInstance(TargetID) == nullptr);
        REFLECT_CHECK(FObjectRegistry::Get().FindSharedInstance(TargetID) == Target);
        SharedReferences.Single.Reset();
        SharedReferences.Array.Empty();
        SharedReferences.Map.Empty();
        REFLECT_CHECK(FObjectRegistry::Get().FindInstance(TargetID) == nullptr);
        REFLECT_CHECK(FObjectRegistry::Get().FindSharedInstance(TargetID) == nullptr);
        REFLECT_CHECK(Registry.UnregisterType<FSharedReferenceContainers>("Tests_Tests"));
    }

    // ---- Code generation -------------------------------------------------------
    RREFLECT_TYPE_WITH_KIND(ReflectionTest::FEmpty, "Tests_Tests", ETypeKind::Class);

    {
        // FPlayerData was registered through the macros, so it carries source tokens and
        // the generator reproduces the declaration as written.
        const FString Generated = ReflectionCodegen::EmitRegistration(*Registry.FindType<FPlayerData>());
        REFLECT_CHECK(Generated.Contains("RREFLECT_TYPE_WITH_PROPERTIES("));
        REFLECT_CHECK(Generated.Contains("    ReflectionTest::FPlayerData,"));
        REFLECT_CHECK(Generated.Contains("\"Tests_Tests\","));
        REFLECT_CHECK(Generated.Contains("ETypeKind::Struct,"));
        REFLECT_CHECK(Generated.Contains("RREFLECT_PROPERTY(ReflectionTest::FPlayerData, Health, \"Health\")"));
        REFLECT_CHECK(Generated.Contains("RREFLECT_PROPERTY(ReflectionTest::FPlayerData, Name, \"Name\")"));
        REFLECT_CHECK(!Generated.Contains(",\n);"));

        FTypeInfo MetadataType = *Registry.FindType<FPlayerData>();
        MetadataType.Metadata = MakeMetadata({
            FMetadataEntry{FString("Config"), FString("Game")}
        });
        MetadataType.Properties[0].Metadata = MakeMetadata({
            FMetadataEntry{FString("Transient"), FString()}
        });
        const FString MetadataGenerated = ReflectionCodegen::EmitRegistration(MetadataType);
        REFLECT_CHECK(MetadataGenerated.Contains(
            "RegisterReflectedTypeWithMetadata<ReflectionTest::FPlayerData>"));
        REFLECT_CHECK(MetadataGenerated.Contains("MakeMetadata"));
        REFLECT_CHECK(MetadataGenerated.Contains("WithMetadata(RREFLECT_PROPERTY("));
        REFLECT_CHECK(MetadataGenerated.Contains("Config"));
        REFLECT_CHECK(MetadataGenerated.Contains("Transient"));

        // A descriptor built by hand carries no source tokens; the generator refuses
        // rather than inventing a C++ name.
        FTypeInfo HandBuilt;
        HandBuilt.Name = "Tests_HandBuilt";
        HandBuilt.OwningModule = "Tests_Tests";
        HandBuilt.Kind = ETypeKind::Struct;
        HandBuilt.Size = sizeof(FInner);
        HandBuilt.Alignment = alignof(FInner);
        REFLECT_CHECK(ReflectionCodegen::EmitRegistration(HandBuilt).IsEmpty());

        // A token-carrying type without properties emits the kind form.
        const FTypeInfo* EmptyType = Registry.FindType<FEmpty>();
        REFLECT_CHECK(EmptyType != nullptr);
        const FString EmptyText = ReflectionCodegen::EmitRegistration(*EmptyType);
        REFLECT_CHECK(EmptyText.Contains("RREFLECT_TYPE_WITH_KIND("));
        REFLECT_CHECK(EmptyText.Contains("    ReflectionTest::FEmpty,"));
        REFLECT_CHECK(EmptyText.Contains("ETypeKind::Class"));
    }

    // Rejection checks run after the visitation fixtures and FEmpty are registered: the
    // serializer is handed real descriptors, not null pointers.
    {
        // Engine references are intentionally not serialized as ordinary member values.
        FVisitable VisitValue;
        TArray<uint8_t> ReferenceBytes;
        FMemoryWriter ReferenceWriter(ReferenceBytes);
        REFLECT_CHECK(!SerializeReflected(ReferenceWriter, &VisitValue, *Registry.FindType<FVisitable>()));
        REFLECT_CHECK(ReferenceWriter.IsError());

        // A class-kind descriptor is never accepted by the generic value serializer.
        FEmpty ClassValue;
        TArray<uint8_t> ClassBytes;
        FMemoryWriter ClassWriter(ClassBytes);
        REFLECT_CHECK(!SerializeReflected(ClassWriter, &ClassValue, *Registry.FindType<FEmpty>()));
        REFLECT_CHECK(ClassWriter.IsError());
    }

    // Thirteen types stay registered under Tests_Tests for the module teardown pass to
    // remove: FPlayerData, three enum fixtures, FSerializableNested, FSerializableRoot,
    // FMapOnly, FEmpty, FEngineObjectRef, FVisitable, FVisitableTree, FVisitableKey and
    // FVisitableKeyedTree.
    REFLECT_CHECK(Registry.CountUnresolvedProperties() == UnresolvedBefore);
    REFLECT_CHECK(Registry.GetRegisteredTypeCount() == InitialTypeCount + 13);
}

#undef REFLECT_CHECK
#undef REFLECT_STRINGIFY
#undef REFLECT_STRINGIFY_IMPL