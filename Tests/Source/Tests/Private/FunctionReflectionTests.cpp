#include "Tests.h"
#include "FunctionReflectionTests.h"

#include "Containers/String.h"
#include "Object/Object.h"
#include "Object/ObjectRegistry.h"
#include "Reflection/FunctionInvocation.h"
#include "Reflection/ReflectionRegistry.h"
#include "Reflection/TypeRegistration.h"

#include <cstdint>

namespace FunctionReflectionTest
{
    // ==========================================================================
    // Value types. FPad is deliberately not polymorphic: a call that lands on the wrong
    // subobject then modifies Pad instead of corrupting a vtable, so the failure is a clean
    // check and not a crash.
    // ==========================================================================

    struct FPad
    {
        int32_t Pad[4] = {};
    };

    struct FCounter
    {
        int32_t Count = 0;

        void Increment() { ++Count; }
        int32_t GetCount() const { return Count; }
    };

    // Registered later in the suite, to prove a function parameter resolves after the fact.
    struct FPayload
    {
        int32_t Value = 0;
    };

    // Inherits FCounter from a base that does NOT sit at offset zero.
    struct FFnPlayer : FPad, FCounter
    {
        float Health = 100.0f;
        int32_t Last = 0;
        FString Name = "Telos";

        void ApplyDamage(float Amount) { Health -= Amount; }
        float GetHealth() const { return Health; }
        int32_t Add(int32_t A, int32_t B) const { return A + B; }
        const FString& GetName() const { return Name; }
        FString MakeLabel(const FString& Prefix) const { return Prefix + Name; }
        void SetPayload(const FPayload& Payload) { Last = Payload.Value; }
        void Fill(float& Out) const { Out = Health; }
        FFnPlayer* Self() { return this; }
        void TakeRvalue(FString&&) {}
        void Quiet() noexcept {}
    };

    struct FDupNames
    {
        void First() {}
        void Second() {}
    };

    // ==========================================================================
    // Engine objects. These register when the module loads; the suite then looks at what
    // RegisterClass<T>() built from the in-class RREFLECT_FUNCTION list.
    // ==========================================================================

    class FTestFunctionObject : public RObject
    {
        RCLASS(FTestFunctionObject)
    public:
        FTestFunctionObject() = default;

        float Health = 100.0f;

        void ApplyDamage(float Amount) { Health -= Amount; }
        float GetHealth() const { return Health; }
        int32_t Scale(int32_t Value) const { return Value * 2; }
        float Scale(float Value) const { return Value * 3.0f; }

        RREFLECT_FUNCTION(ApplyDamage);
        RREFLECT_FUNCTION(GetHealth);
        RREFLECT_FUNCTION_OVERLOAD(Scale, "ScaleInt", int32_t (ThisClass::*)(int32_t) const);
        RREFLECT_FUNCTION_OVERLOAD(Scale, "ScaleFloat", float (ThisClass::*)(float) const);
    };

    class FTestFunctionChild : public FTestFunctionObject
    {
        RCLASS(FTestFunctionChild)
    public:
        FTestFunctionChild() = default;

        int32_t Armor = 5;
        int32_t GetArmor() const { return Armor; }

        RREFLECT_FUNCTION(GetArmor);
    };
}

#define FUNCTION_STRINGIFY_IMPL(Value) #Value
#define FUNCTION_STRINGIFY(Value) FUNCTION_STRINGIFY_IMPL(Value)
#define FUNCTION_CHECK(Expression) \
    Verify((Expression), #Expression, "FunctionReflectionTests.cpp:" FUNCTION_STRINGIFY(__LINE__))

void RunFunctionReflectionTests(FReflectionVerifyCheck Verify)
{
    using namespace FunctionReflectionTest;

    FReflectionRegistry& Registry = FReflectionRegistry::Get();
    const int32_t InitialTypeCount = Registry.GetRegisteredTypeCount();
    const int32_t UnresolvedBefore = Registry.CountUnresolvedFunctionTypes();

    const FArgumentList NoArguments;

    // ---- Description: the compiler's view of the signature ---------------------
    const FFunctionInfo Damage = RREFLECT_FUNCTION_PARAMETERS(FFnPlayer, ApplyDamage, "ApplyDamage", "Amount");
    FUNCTION_CHECK(Damage.Name == "ApplyDamage");
    FUNCTION_CHECK(Damage.SourceOwnerName == "FFnPlayer");
    FUNCTION_CHECK(Damage.SourceFunctionName == "ApplyDamage");
    FUNCTION_CHECK(Damage.bReturnsVoid && Damage.ReturnTypeName == nullptr);
    FUNCTION_CHECK(!Damage.bIsConst);
    FUNCTION_CHECK(Damage.Parameters.Num() == 1);
    FUNCTION_CHECK(Damage.Parameters[0].Name == "Amount");
    FUNCTION_CHECK(Damage.Parameters[0].TypeName == QualifiedTypeName<float>());
    FUNCTION_CHECK(!Damage.Parameters[0].bIsReference && !Damage.Parameters[0].bIsPointer);
    FUNCTION_CHECK(Damage.IsInvokable());
    FUNCTION_CHECK(Damage.FindParameter("Amount") == &Damage.Parameters[0]);
    FUNCTION_CHECK(Damage.FindParameter("Missing") == nullptr);

    const FFunctionInfo GetHealth = RREFLECT_FUNCTION(FFnPlayer, GetHealth);
    FUNCTION_CHECK(GetHealth.bIsConst && !GetHealth.bReturnsVoid);
    FUNCTION_CHECK(GetHealth.ReturnTypeName == QualifiedTypeName<float>());
    FUNCTION_CHECK(GetHealth.Parameters.Num() == 0);

    const FFunctionInfo GetName = RREFLECT_FUNCTION(FFnPlayer, GetName);
    FUNCTION_CHECK(GetName.bReturnsReference && GetName.bReturnsConst && !GetName.bReturnsPointer);

    const FFunctionInfo Self = RREFLECT_FUNCTION(FFnPlayer, Self);
    FUNCTION_CHECK(Self.bReturnsPointer && !Self.bReturnsConst);
    FUNCTION_CHECK(Self.IsInvokable());

    const FFunctionInfo Fill = RREFLECT_FUNCTION(FFnPlayer, Fill);
    FUNCTION_CHECK(Fill.Parameters[0].bIsReference && !Fill.Parameters[0].bIsConst);
    FUNCTION_CHECK(Fill.IsInvokable());

    const FFunctionInfo TakeRvalue = RREFLECT_FUNCTION(FFnPlayer, TakeRvalue);
    FUNCTION_CHECK(TakeRvalue.Parameters.Num() == 1 && TakeRvalue.Parameters[0].bIsRValueReference);
    FUNCTION_CHECK(!TakeRvalue.IsInvokable());   // described, not invokable

    const FFunctionInfo Quiet = RREFLECT_FUNCTION(FFnPlayer, Quiet);
    FUNCTION_CHECK(Quiet.IsInvokable());

    // ---- Invocation: values, references, pointers ------------------------------
    FFnPlayer Player;
    FReturnValue NoReturn;

    {
        float Amount = 25.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Amount));
        FUNCTION_CHECK(Damage.Call(&Player, Arguments, NoReturn));
        FUNCTION_CHECK(Player.Health == 75.0f);
    }

    {
        float Result = 0.0f;
        FReturnValue Return;
        Return.Data = &Result;
        FUNCTION_CHECK(GetHealth.Call(&Player, NoArguments, Return));
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(Result == 75.0f);
    }

    {
        const FFunctionInfo Add = RREFLECT_FUNCTION(FFnPlayer, Add);
        int32_t A = 2;
        int32_t B = 3;
        int32_t Sum = 0;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(A));
        Arguments.Add(MakeArgument(B));
        FReturnValue Return;
        Return.Data = &Sum;
        FUNCTION_CHECK(Add.Call(&Player, Arguments, Return));
        FUNCTION_CHECK(Sum == 5);
    }

    {
        // const T& return: the invoker writes the address of the referred object.
        const void* Referred = nullptr;
        FReturnValue Return;
        Return.Data = &Referred;
        FUNCTION_CHECK(GetName.Call(&Player, NoArguments, Return));
        FUNCTION_CHECK(!Return.bConstructed);
        FUNCTION_CHECK(Referred == &Player.Name);
    }

    {
        // T* return.
        FFnPlayer* Pointer = nullptr;
        FReturnValue Return;
        Return.Data = &Pointer;
        FUNCTION_CHECK(Self.Call(&Player, NoArguments, Return));
        FUNCTION_CHECK(Pointer == &Player);
    }

    {
        // const T& parameter, value return built into caller storage and destroyed through the
        // registered type's own operations.
        const FFunctionInfo MakeLabel = RREFLECT_FUNCTION(FFnPlayer, MakeLabel);
        FString Prefix = "Hi-";
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Prefix));

        alignas(FString) unsigned char Storage[sizeof(FString)];
        FReturnValue Return;
        Return.Data = Storage;
        FUNCTION_CHECK(MakeLabel.Call(&Player, Arguments, Return));
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(*reinterpret_cast<FString*>(Storage) == "Hi-Telos");

        const FTypeInfo* StringType = Registry.FindType<FString>();
        FUNCTION_CHECK(StringType != nullptr && StringType->Operations.Destruct != nullptr);
        StringType->Operations.Destruct(Storage);
    }

    {
        // Non-const T& parameter: the callee writes through the caller's object.
        float Out = 0.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Out));
        FUNCTION_CHECK(Fill.Call(&Player, Arguments, NoReturn));
        FUNCTION_CHECK(Out == Player.Health);
    }

    FUNCTION_CHECK(Quiet.Call(&Player, NoArguments, NoReturn));

    // ---- A function declared on a base that is not at offset zero --------------
    {
        const FFunctionInfo Increment = RREFLECT_FUNCTION(FFnPlayer, Increment);
        const FFunctionInfo GetCount = RREFLECT_FUNCTION(FFnPlayer, GetCount);

        FFnPlayer Other;
        // Precondition of the check: the base subobject really sits away from the owner.
        FUNCTION_CHECK(static_cast<void*>(static_cast<FCounter*>(&Other)) != static_cast<void*>(&Other));

        FUNCTION_CHECK(Increment.Call(&Other, NoArguments, NoReturn));
        FUNCTION_CHECK(Other.Count == 1);    // reached FCounter::Count ...
        FUNCTION_CHECK(Other.Pad[0] == 0);   // ... and not the first base's storage

        int32_t Count = 0;
        FReturnValue Return;
        Return.Data = &Count;
        const FFnPlayer* ConstOther = &Other;
        FUNCTION_CHECK(GetCount.CallConst(ConstOther, NoArguments, Return));
        FUNCTION_CHECK(Count == 1);
    }

    // ---- Argument validation ---------------------------------------------------
    {
        const float HealthBefore = Player.Health;
        double Wrong = 1.0 / 3.0;

        // No type at all: refused, not reinterpreted as a float.
        FArgumentList Untyped;
        Untyped.Add(nullptr, &Wrong);
        FUNCTION_CHECK(!Damage.Call(&Player, Untyped, NoReturn));

        // The wrong type: refused.
        FArgumentList WrongTyped;
        WrongTyped.Add(MakeArgument(Wrong));
        FUNCTION_CHECK(MakeArgument(Wrong).Type == Registry.FindType<double>());
        FUNCTION_CHECK(!Damage.Call(&Player, WrongTyped, NoReturn));
        FUNCTION_CHECK(Player.Health == HealthBefore);

        // Count, instance and storage.
        float Amount = 1.0f;
        FArgumentList Good;
        Good.Add(MakeArgument(Amount));
        FUNCTION_CHECK(!Damage.Call(&Player, NoArguments, NoReturn));
        FUNCTION_CHECK(!Damage.Call(nullptr, Good, NoReturn));
        FUNCTION_CHECK(!GetHealth.Call(&Player, NoArguments, NoReturn));   // value return needs storage

        // A type that is not registered yet produces no Type, so the call is refused.
        const FFunctionInfo SetPayload = RREFLECT_FUNCTION(FFnPlayer, SetPayload);
        FPayload Payload;
        Payload.Value = 7;
        FArgumentList PayloadArguments;
        PayloadArguments.Add(MakeArgument(Payload));
        FUNCTION_CHECK(MakeArgument(Payload).Type == nullptr);
        FUNCTION_CHECK(!SetPayload.Call(&Player, PayloadArguments, NoReturn));
    }

    // ---- Checked wrappers ------------------------------------------------------
    {
        float Amount = 1.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Amount));

        const FFnPlayer* ConstPlayer = &Player;
        FUNCTION_CHECK(!Damage.CallConst(ConstPlayer, Arguments, NoReturn));   // non-const function
        FUNCTION_CHECK(!TakeRvalue.Call(&Player, NoArguments, NoReturn));      // described, not invokable
    }

    // ---- Registration with functions, resolution and teardown order -------------
    FUNCTION_CHECK(RREFLECT_TYPE_WITH_MEMBERS(
        FFnPlayer,
        "Tests_Tests",
        ETypeKind::Struct,
        RREFLECT_FUNCTION(FFnPlayer, ApplyDamage),
        RREFLECT_FUNCTION(FFnPlayer, GetHealth),
        RREFLECT_FUNCTION(FFnPlayer, Increment),
        RREFLECT_FUNCTION(FFnPlayer, SetPayload)) == ETypeRegistrationResult::Registered);

    const FTypeInfo* PlayerType = Registry.FindType<FFnPlayer>();
    FUNCTION_CHECK(PlayerType != nullptr);
    FUNCTION_CHECK(PlayerType->Functions.Num() == 4);
    FUNCTION_CHECK(PlayerType->FindFunction("GetHealth") != nullptr);
    FUNCTION_CHECK(PlayerType->FindFunction("Missing") == nullptr);
    FUNCTION_CHECK(PlayerType->FindFunction("GetHealth")->ReturnType == Registry.FindType<float>());

    {
        // Called through the registry-owned descriptor, as a consumer would.
        float Amount = 5.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Amount));
        FFnPlayer Target;
        FUNCTION_CHECK(PlayerType->FindFunction("ApplyDamage")->Call(&Target, Arguments, NoReturn));
        FUNCTION_CHECK(Target.Health == 95.0f);
    }

    // FPayload is not registered yet: its parameter waits, like a property of an unknown type.
    const FFunctionInfo* RegisteredSetPayload = PlayerType->FindFunction("SetPayload");
    FUNCTION_CHECK(RegisteredSetPayload != nullptr);
    FUNCTION_CHECK(RegisteredSetPayload->Parameters[0].Type == nullptr);
    FUNCTION_CHECK(Registry.CountUnresolvedFunctionTypes() == UnresolvedBefore + 1);

    FUNCTION_CHECK(Registry.RegisterType<FPayload>("Tests_Tests", ETypeKind::Struct) == ETypeRegistrationResult::Registered);
    FUNCTION_CHECK(RegisteredSetPayload->Parameters[0].Type == Registry.FindType<FPayload>());
    FUNCTION_CHECK(Registry.CountUnresolvedFunctionTypes() == UnresolvedBefore);

    {
        // With the type registered, the same call now goes through.
        FPayload Payload;
        Payload.Value = 7;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Payload));
        FFnPlayer Target;
        FUNCTION_CHECK(MakeArgument(Payload).Type == Registry.FindType<FPayload>());
        FUNCTION_CHECK(RegisteredSetPayload->Call(&Target, Arguments, NoReturn));
        FUNCTION_CHECK(Target.Last == 7);
    }

    // ---- Duplicate registrations: signatures must agree -------------------------
    {
        FTypeInfo Same = *PlayerType;
        FUNCTION_CHECK(Registry.RegisterType(Same) == ETypeRegistrationResult::AlreadyRegistered);

        FTypeInfo FewerFunctions = *PlayerType;
        FewerFunctions.Functions.RemoveAt(0);
        FUNCTION_CHECK(Registry.RegisterType(FewerFunctions) == ETypeRegistrationResult::Failed);

        FTypeInfo OtherSignature = *PlayerType;
        OtherSignature.Functions[0] = MakeFunction<FFnPlayer, &FFnPlayer::GetHealth>("ApplyDamage", "FFnPlayer", "GetHealth");
        FUNCTION_CHECK(Registry.RegisterType(OtherSignature) == ETypeRegistrationResult::Failed);

        // The rejected descriptors did not replace the original.
        FUNCTION_CHECK(Registry.FindType<FFnPlayer>() == PlayerType);
        FUNCTION_CHECK(PlayerType->Functions.Num() == 4);
    }

    // ---- Validation: names are the lookup key -----------------------------------
    {
        const ETypeRegistrationResult Duplicate = RegisterReflectedType<FDupNames>(
            "Tests_Tests",
            ETypeKind::Struct,
            "FDupNames",
            MakeFunction<FDupNames, &FDupNames::First>("Same", "FDupNames", "First"),
            MakeFunction<FDupNames, &FDupNames::Second>("Same", "FDupNames", "Second"));
        FUNCTION_CHECK(Duplicate == ETypeRegistrationResult::Failed);
        FUNCTION_CHECK(Registry.FindType<FDupNames>() == nullptr);

        const ETypeRegistrationResult Unnamed = RegisterReflectedType<FDupNames>(
            "Tests_Tests",
            ETypeKind::Struct,
            "FDupNames",
            MakeFunction<FDupNames, &FDupNames::First>("", "FDupNames", "First"));
        FUNCTION_CHECK(Unnamed == ETypeRegistrationResult::Failed);
    }

    // ---- A type a function signature names cannot leave first -------------------
    FUNCTION_CHECK(!Registry.UnregisterType<FPayload>("Tests_Tests"));
    FUNCTION_CHECK(Registry.FindType<FPayload>() != nullptr);
    FUNCTION_CHECK(Registry.UnregisterType<FFnPlayer>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FPayload>("Tests_Tests"));
    FUNCTION_CHECK(Registry.GetRegisteredTypeCount() == InitialTypeCount);

    // ---- RObject classes: functions reach the class through RegisterClass<T>() --
    FObjectRegistry& Objects = FObjectRegistry::Get();

    const FClassInfo* ObjectClass = Objects.FindClass(FTestFunctionObject::StaticClassName());
    FUNCTION_CHECK(ObjectClass != nullptr);
    FUNCTION_CHECK(ObjectClass->GetTypeInfo() == Registry.FindType<FTestFunctionObject>());
    FUNCTION_CHECK(ObjectClass->GetFunctions().Num() == 4);
    FUNCTION_CHECK(ObjectClass->FindFunction("ApplyDamage") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("GetHealth") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleInt") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleFloat") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("Scale") == nullptr);   // overloads use their display names
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleInt")->Parameters[0].TypeName == QualifiedTypeName<int32_t>());
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleFloat")->Parameters[0].TypeName == QualifiedTypeName<float>());

    const FClassInfo* ChildClass = Objects.FindClass(FTestFunctionChild::StaticClassName());
    FUNCTION_CHECK(ChildClass != nullptr);
    FUNCTION_CHECK(ChildClass->GetFunctions().Num() == 1);                       // only what it declares
    FUNCTION_CHECK(ChildClass->FindFunction("GetArmor") != nullptr);
    FUNCTION_CHECK(ChildClass->GetTypeInfo()->FindFunction("ApplyDamage") == nullptr);   // not copied down
    FUNCTION_CHECK(ChildClass->FindFunction("ApplyDamage") == ObjectClass->FindFunction("ApplyDamage"));   // found via the chain

    {
        FTestFunctionChild* Child = NewObject<FTestFunctionChild>();
        FUNCTION_CHECK(Child != nullptr);

        // The inherited function was registered on the base type, so the instance is the
        // address of that base.
        FTestFunctionObject* AsBase = Child;

        float Amount = 25.0f;
        FArgumentList DamageArguments;
        DamageArguments.Add(MakeArgument(Amount));
        FUNCTION_CHECK(ChildClass->FindFunction("ApplyDamage")->Call(AsBase, DamageArguments, NoReturn));
        FUNCTION_CHECK(Child->Health == 75.0f);

        int32_t IntValue = 4;
        int32_t IntResult = 0;
        FArgumentList IntArguments;
        IntArguments.Add(MakeArgument(IntValue));
        FReturnValue IntReturn;
        IntReturn.Data = &IntResult;
        FUNCTION_CHECK(ChildClass->FindFunction("ScaleInt")->Call(AsBase, IntArguments, IntReturn));
        FUNCTION_CHECK(IntResult == 8);

        float FloatValue = 2.0f;
        float FloatResult = 0.0f;
        FArgumentList FloatArguments;
        FloatArguments.Add(MakeArgument(FloatValue));
        FReturnValue FloatReturn;
        FloatReturn.Data = &FloatResult;
        FUNCTION_CHECK(ChildClass->FindFunction("ScaleFloat")->Call(AsBase, FloatArguments, FloatReturn));
        FUNCTION_CHECK(FloatResult == 6.0f);

        int32_t Armor = 0;
        FReturnValue ArmorReturn;
        ArmorReturn.Data = &Armor;
        FUNCTION_CHECK(ChildClass->FindFunction("GetArmor")->Call(Child, NoArguments, ArmorReturn));
        FUNCTION_CHECK(Armor == 5);

        // A scale call with the other overload's argument type is refused.
        FUNCTION_CHECK(!ChildClass->FindFunction("ScaleInt")->Call(AsBase, FloatArguments, IntReturn));

        Destroy(Child);
    }
}

#undef FUNCTION_CHECK
#undef FUNCTION_STRINGIFY
#undef FUNCTION_STRINGIFY_IMPL
