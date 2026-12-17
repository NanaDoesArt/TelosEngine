#include "StartupInfrastructureTests.h"

#include "Config/ConfigFile.h"
#include "Config/ConfigSystem.h"
#include "Engine/DefaultEngine.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Object/Object.h"
#include "Templates/WeakObjectPtr.h"
#include "Modules/ModuleManager.h"
#include "Modules/ModuleApi.h"
#include "Object/ObjectSerialization.h"
#include "ReflectionRegistry.h"
#include "Serialization.h"
#include "TypeRegistration.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <stdexcept>

namespace StartupInfrastructureTest
{
    // A minimal two-level engine hierarchy. The base/derived split proves that the record's
    // class path reconstructs the concrete class, while the payload carries both levels.
    class FTestEngineBase : public RObject
    {
        RCLASS_LEGACY(FTestEngineBase)
    public:
        FTestEngineBase() = default;

        int32_t BaseValue = 7;

        void Serialize(FArchive& Ar) override
        {
            Super::Serialize(Ar);
            Ar << BaseValue;
        }
    };

    class FTestEngineSubclass : public FTestEngineBase
    {
        RCLASS_LEGACY(FTestEngineSubclass)
    public:
        FTestEngineSubclass() = default;

        int32_t DerivedValue = 11;
        float Ratio = 1.5f;

        void Serialize(FArchive& Ar) override
        {
            Super::Serialize(Ar);
            Ar << DerivedValue;
            Ar << Ratio;
        }
    };

    // A third level verifies that typed resolution accepts arbitrary descendants,
    // not merely direct children of the requested base.
    class FTestEngineSpecialization : public FTestEngineSubclass
    {
        RCLASS_LEGACY(FTestEngineSpecialization)
    public:
        FTestEngineSpecialization() = default;
    };

    // Unrelated to FTestEngineBase on purpose: it exercises the required-base rejection.
    class FTestOtherEngine : public RObject
    {
        RCLASS_LEGACY(FTestOtherEngine)
    public:
        FTestOtherEngine() = default;

        int32_t Value = 3;

        void Serialize(FArchive& Ar) override
        {
            Super::Serialize(Ar);
            Ar << Value;
        }
    };

    // RObject deliberately is not the first base. A pointer converted to RObject* then points
    // into the middle of the complete object, which is exactly the case the complete-object
    // convention exists for.
    class FTestOffsetFirstBase
    {
    public:
        virtual ~FTestOffsetFirstBase() = default;
        virtual int32_t OffsetTag() const { return 1; }
    };

    class FTestOffsetEngine : public FTestOffsetFirstBase, public RObject
    {
        RCLASS_LEGACY(FTestOffsetEngine)
    public:
        FTestOffsetEngine() = default;
        int32_t OffsetTag() const override { return 2; }
    };

    struct FTestReferenceHolder
    {
        FTestOffsetEngine* Engine = nullptr;
    };

    struct FTestNamespacedValue
    {
        int32_t Value = 0;
    };

    // No default constructor: registration can describe how to read and clear the array, but
    // it cannot provide AddDefault, so the array is save-only.
    struct FTestSaveOnlyElement
    {
        explicit FTestSaveOnlyElement(int32_t InValue) : Value(InValue) {}
        FTestSaveOnlyElement() = delete;

        int32_t Value = 0;
    };

    struct FTestSaveOnlyArrayHolder
    {
        TArray<FTestSaveOnlyElement> Items;
    };

    struct FTestSaveOnlyMapHolder
    {
        TMap<int32_t, FTestSaveOnlyElement> Items;
    };

    // Graph fixture with direct reflected object references. The references deliberately
    // form a cycle, and Root's Second member points past First to exercise forward lookup.
    class FTestGraphNode : public RObject
    {
        RCLASS_LEGACY(FTestGraphNode)
    public:
        RObject* First = nullptr;
        RObject* Second = nullptr;
        int32_t Value = 0;
        inline static bool bThrowOnLoad = false;

        void Serialize(FArchive& Ar) override
        {
            Super::Serialize(Ar);
            SerializeReflected(Ar, *this);
            if (Ar.IsLoading() && bThrowOnLoad)
                throw std::runtime_error("Simulated graph payload failure");
        }
    };

    const bool bGraphNodeFirstProperty =
        TClassReflection<FTestGraphNode>::AddProperty(
            RREFLECT_PROPERTY_REF(FTestGraphNode, First, "First"));
    const bool bGraphNodeSecondProperty =
        TClassReflection<FTestGraphNode>::AddProperty(
            RREFLECT_PROPERTY_REF(FTestGraphNode, Second, "Second"));
    const bool bGraphNodeValueProperty =
        TClassReflection<FTestGraphNode>::AddProperty(
            RREFLECT_PROPERTY(FTestGraphNode, Value, "Value"));
}

static_assert(TELOS_MODULE_ABI_VERSION == 1u,
    "The engine tests must compile against the expected versioned module ABI.");

REGISTER_OBJECT_CLASS(StartupInfrastructureTest::FTestGraphNode)

void RunStartupInfrastructureTests(FReflectionVerifyCheck Verify)
{
    using namespace StartupInfrastructureTest;

    // This suite runs from Tests_Tests::StartupModule(). Reaching this point proves
    // the host queried and validated the exported API, created the opaque module instance,
    // and entered the adapter's Startup() callback. IsModuleLoaded() intentionally remains
    // false until StartupModule() returns and the manager commits the Started state.
    {
        FModuleManager& Modules = FModuleManager::Get();
        Verify(
            Modules.GetModuleLifetimePolicy("Tests_Tests") == EModuleLifetimePolicy::Unloadable &&
            !Modules.IsModuleUnloading("Tests_Tests"),
            "ModuleStartsThroughVersionedApi",
            "The versioned API was validated, the module instance was created, and StartupModule is executing."
        );
    }

    // 0. Module lifetime policy is explicit and enforced before teardown starts.
    {
        FModuleManager& Modules = FModuleManager::Get();
        Verify(
            Modules.GetModuleLifetimePolicy("Engine_Core") == EModuleLifetimePolicy::Resident,
            "CoreModuleIsResident",
            "Core advertises a resident lifetime because it owns process-wide services."
        );
        Verify(
            Modules.GetModuleLifetimePolicy("Engine_Reflection") == EModuleLifetimePolicy::Resident,
            "ReflectionModuleIsResident",
            "Reflection owns built-in type descriptors and operation pointers that must remain mapped while other modules use them."
        );
        Verify(
            Modules.GetModuleLifetimePolicy("Tests_Tests") == EModuleLifetimePolicy::Unloadable,
            "ModulesDefaultToUnloadable",
            "Modules that do not override the policy default to unloadable."
        );
        Verify(
            Modules.GetModuleLifetimePolicy("Engine_Engine") == EModuleLifetimePolicy::Resident,
            "NativeDependenciesInheritResidentLifetime",
            "A module natively linked by the resident Launch module is promoted to resident too."
        );
        Verify(
            Modules.GetModuleLifetimePolicy("Engine_Surface") == EModuleLifetimePolicy::Resident,
            "TransitiveNativeDependenciesInheritResidentLifetime",
            "Native dependencies of a resident dependency are promoted transitively."
        );

        const bool bCoreUnloaded = Modules.UnloadModule("Engine_Core");
        Verify(
            !bCoreUnloaded && Modules.IsModuleLoaded("Engine_Core"),
            "ResidentModuleCannotUnloadAtRuntime",
            "A resident module rejects runtime unload without entering its teardown lifecycle."
        );
    }

    static_assert(TIsRObjectType<FTestEngineBase>::value,
        "RObject-derived classes must be recognized by Core smart-pointer ownership traits.");
    static_assert(TIsRObjectType<FTestEngineSubclass>::value,
        "The ownership trait must recognize indirect RObject subclasses.");

    Verify(
        TIsRObjectType<FTestEngineBase>::value && TIsRObjectType<FTestEngineSubclass>::value,
        "RObjectSmartPointerTrait",
        "Core's ownership trait recognizes direct and indirect RObject subclasses."
    );

    // Weak object handles are identity-based, non-owning keys. Their hash remains
    // stable after the target is destroyed, while IsValid() reflects object lifetime.
    {
        TWeakObjectPtr<FTestEngineSubclass> EmptyWeak;
        Verify(
            EmptyWeak == nullptr,
            "WeakObjectPtrNullComparison",
            "An empty weak object handle compares equal to nullptr."
        );

        FTestEngineSubclass* Target = NewObject<FTestEngineSubclass>();
        TWeakObjectPtr<FTestEngineSubclass> Weak(Target);
        TMap<TWeakObjectPtr<FTestEngineSubclass>, int32_t> WeakMap;
        WeakMap.Add(Weak, 42);
        const int32_t* FoundValue = WeakMap.Find(Weak);
        Verify(
            Target != nullptr && FoundValue && *FoundValue == 42,
            "WeakObjectPtrHashKey",
            "A weak object handle can be used as a TMap key."
        );

        Destroy(Target);
        Verify(
            !Weak.IsValid() && WeakMap.Find(Weak) != nullptr,
            "WeakObjectPtrStableIdentityAfterDestroy",
            "Destroying the object expires the handle without changing its identity or map hash."
        );
    }

    // 1. INI reader: sections, comments, whitespace, quotes, duplicates, and malformed input.
    {
        FConfigFile Config;
        FString Error;
        const bool bParsed = FConfigFile::Parse(FString(
            "; project settings\n"
            "[Engine]\n"
            "EngineClass = \"/Script/Game::Game.WGameEngine\"\n"
            "\n"
            "[engine]\n"
            "ENGINECLASS=Second\n"
            "\n"
            "[Other]\n"
            "Key = Value With Spaces\n"
            "# trailing comment\n"), Config, &Error);

        Verify(
            bParsed && Error.IsEmpty(),
            "ConfigParse",
            "INI text with sections, comments, whitespace, and a quoted value parses."
        );
        Verify(
            Config.GetValue("Engine", "EngineClass") == "Second",
            "ConfigCaseAndDuplicates",
            "Section and key lookup is case-insensitive and a later duplicate replaces the earlier value."
        );
        Verify(
            Config.GetValue("Other", "Key") == "Value With Spaces",
            "ConfigValueText",
            "Surrounding whitespace is trimmed and interior spaces are preserved."
        );
        Verify(
            Config.GetValue("Missing", "Key", "Default") == "Default",
            "ConfigDefault",
            "An absent section/key pair returns the supplied default."
        );
    }

    {
        FConfigFile Config;
        FString Error;
        const bool bParsed = FConfigFile::Parse(FString("[Broken\nKey=Value\n"), Config, &Error);
        Verify(
            !bParsed && !Error.IsEmpty() && Config.Num() == 0,
            "ConfigMalformedRejected",
            "A malformed section header is rejected without exposing partially parsed entries."
        );

        const bool bRecovered = FConfigFile::Parse(FString("[Engine]\nEngineClass=Recovered\n"), Config, &Error);
        Verify(
            bRecovered && Error.IsEmpty() &&
            Config.GetValue("Engine", "EngineClass") == "Recovered",
            "ConfigParseRecovery",
            "A successful parse replaces prior state and clears a stale diagnostic."
        );
    }

    // The Config service owns category discovery and provides typed access
    // without requiring callers to locate or open each .ini file themselves.
    {
        const std::filesystem::path Directory =
            std::filesystem::temp_directory_path() / "TelosEngineConfigServiceTests";
        std::error_code FileError;
        std::filesystem::remove_all(Directory, FileError);
        FileError.clear();
        std::filesystem::create_directories(Directory, FileError);

        bool bFilesWritten = !FileError;
        if (bFilesWritten)
        {
            std::ofstream EngineFile(Directory / "Engine.ini", std::ios::binary);
            std::ofstream GameFile(Directory / "Game.ini", std::ios::binary);
            bFilesWritten = EngineFile.is_open() && GameFile.is_open();
            if (bFilesWritten)
            {
                EngineFile << "[Engine]\nFrameRate=144\n";
                GameFile << "[Game]\nDisplayName=Telos\n";
            }
        }

        FString Error;
        std::string ExplicitArgument = "--EngineConfig=" + (Directory / "Engine.ini").string();
        char ProgramName[] = "Tests";
        char* Arguments[] = { ProgramName, ExplicitArgument.data() };
        const bool bLoaded = bFilesWritten && FConfigSystem::Get().Initialize(2, Arguments, &Error);
        Verify(
            bLoaded && Error.IsEmpty() && FConfigSystem::Get().IsLoaded(),
            "ConfigServiceInitialized",
            "The module-owned configuration service loads the selected directory."
        );
        Verify(
            FConfigSystem::Get().GetValue<double>("Engine", "FrameRate", 60.0) == 144.0 &&
            FConfigSystem::Get().GetString("Game", "Game", "DisplayName") == "Telos",
            "ConfigServiceCategoryAccess",
            "FConfigSystem::Get() provides concise typed access to the primary and named category files."
        );

        std::string MissingConfigArgument = "--EngineConfig=" + (Directory / "Missing.ini").string();
        char* MissingConfigArguments[] = { ProgramName, MissingConfigArgument.data() };
        Verify(
            !FConfigSystem::Get().Initialize(2, MissingConfigArguments, &Error) &&
            !Error.IsEmpty() && !FConfigSystem::Get().IsLoaded(),
            "ConfigServiceRejectsMissingExplicitFile",
            "An explicitly requested missing config file is rejected centrally and leaves no stale loaded state."
        );

        FConfigSystem::Get().Reset();
        std::filesystem::remove_all(Directory, FileError);
    }

    // Layered config merges in caller-supplied priority order and persists only user overrides.
    {
        const std::filesystem::path Root =
            std::filesystem::temp_directory_path() / "TelosEngineLayeredConfigTests";
        const std::filesystem::path Base = Root / "Base";
        const std::filesystem::path Project = Root / "Project";
        const std::filesystem::path User = Root / "Saved" / "Config";
        std::error_code Error;
        std::filesystem::remove_all(Root, Error);
        Error.clear();
        std::filesystem::create_directories(Base, Error);
        std::filesystem::create_directories(Project, Error);
        std::filesystem::create_directories(User, Error);

        bool bWritten = !Error;
        if (bWritten)
        {
            std::ofstream BaseFile(Base / "BaseEngine.ini", std::ios::binary);
            std::ofstream ProjectFile(Project / "DefaultEngine.ini", std::ios::binary);
            std::ofstream UserFile(User / "Engine.ini", std::ios::binary);
            bWritten = BaseFile.is_open() && ProjectFile.is_open() && UserFile.is_open();
            if (bWritten)
            {
                BaseFile << "[Engine]\nFrameRate=60\nBaseOnly=Preserved\n";
                ProjectFile << "[Engine]\nFrameRate=120\nProjectOnly=Present\n";
                UserFile << "[Engine]\nFrameRate=130\nUserOnly=Existing\n";
            }
        }

        const FString Layers[] = {
            FString(Base.string().c_str()),
            FString(Project.string().c_str()),
            FString(User.string().c_str())
        };
        FString ErrorText;
        const bool bLayered = bWritten &&
            FConfigSystem::Get().LoadFromLayeredDirectories(
                Layers, 3, &ErrorText, FString(User.string().c_str()));
        Verify(
            bLayered && ErrorText.IsEmpty() &&
            FConfigSystem::Get().GetValue<int32_t>("Engine", "FrameRate", 0) == 130 &&
            FConfigSystem::Get().GetString("Engine", "BaseOnly") == "Preserved" &&
            FConfigSystem::Get().GetString("Engine", "ProjectOnly") == "Present" &&
            FConfigSystem::Get().GetString("Engine", "UserOnly") == "Existing",
            "ConfigLayerPrecedence",
            "User settings override project defaults, which override engine defaults, while unrelated values remain available."
        );

        FConfigSystem::Get().SetString("Engine", "Engine", "FrameRate", FString("144"));
        const bool bSaved = FConfigSystem::Get().SaveCategory(FString("Engine"), &ErrorText);
        FConfigFile RoundTrip;
        const bool bReloaded = bSaved &&
            FConfigFile::LoadFromFile(FString((User / "Engine.ini").string().c_str()), RoundTrip, &ErrorText);
        Verify(
            bReloaded && ErrorText.IsEmpty() &&
            RoundTrip.GetValue("Engine", "FrameRate") == "144" &&
            RoundTrip.GetValue("Engine", "UserOnly") == "Existing" &&
            !RoundTrip.HasValue("Engine", "BaseOnly") &&
            !RoundTrip.HasValue("Engine", "ProjectOnly"),
            "ConfigSerializationRoundTrip",
            "Saving writes user-owned overrides only, preserving existing user values without copying engine or project defaults."
        );

        std::filesystem::remove_all(Root, Error);
        FConfigSystem::Get().Reset();
    }

    // 1a. Reflected Config metadata applies values to Config-marked RObject properties.
    {
        FObjectRegistry& Objects = FObjectRegistry::Get();
        const FClassInfo* DefaultEngineClass =
            Objects.FindClass(RDefaultEngine::StaticClassName());
        Verify(
            DefaultEngineClass != nullptr &&
            DefaultEngineClass->GetTypeInfo()->Metadata.Find("Config") != nullptr,
            "DefaultEngineDeclaresConfigCategory",
            "RDefaultEngine declares its Engine config category through reflected type metadata."
        );

        RDefaultEngine* ConfiguredEngine = NewObject<RDefaultEngine>();
        Verify(
            ConfiguredEngine != nullptr,
            "ConfigObjectCreated",
            "A reflected engine object can be constructed before its initialization callback."
        );

        if (ConfiguredEngine && DefaultEngineClass)
        {
            const std::string ConfigText =
                "[" + std::string(DefaultEngineClass->GetPath().CStr()) + "]\n"
                "WindowTitle=\"Configured Test Window\"\n"
                "WindowWidth=1440\n"
                "WindowHeight=900\n";
            FConfigFile ObjectConfig;
            FString Error;
            const bool bParsed = FConfigFile::Parse(
                FString(ConfigText.c_str()), ObjectConfig, &Error);
            const bool bApplied = bParsed &&
                FConfigSystem::Get().ApplyObjectConfig(
                    *ConfiguredEngine, ObjectConfig, FString("Engine"), &Error);

            Verify(
                bApplied && Error.IsEmpty() &&
                ConfiguredEngine->GetWindowTitle() == "Configured Test Window" &&
                ConfiguredEngine->GetWindowWidth() == 1440 &&
                ConfiguredEngine->GetWindowHeight() == 900,
                "ReflectedObjectConfigApplied",
                "Config metadata selects the category and applies parsed values through reflected property accessors."
            );

            Destroy(ConfiguredEngine);
        }
    }

    // 2. Class identity resolution by canonical path and by qualified name.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        const FClassInfo* Base = Registry.FindClass(FTestEngineBase::StaticClassName());
        const FClassInfo* Derived = Registry.FindClass(FTestEngineSubclass::StaticClassName());
        const FClassInfo* Specialization = Registry.FindClass(FTestEngineSpecialization::StaticClassName());
        const FClassInfo* Other = Registry.FindClass(FTestOtherEngine::StaticClassName());

        Verify(
            Base != nullptr && Derived != nullptr && Specialization != nullptr &&
            Other != nullptr && Derived->SuperClass == Base &&
            Specialization->SuperClass == Derived,
            "StartupClassesRegistered",
            "The test engine hierarchy is registered and linked through FClassInfo::SuperClass."
        );
        Verify(
            Derived != nullptr && Registry.ResolveClass(Derived->GetPath()) == Derived,
            "ResolveClassByPath",
            "The canonical reflected path resolves to its class."
        );
        Verify(
            Derived != nullptr && Registry.ResolveClass(Derived->GetName()) == Derived,
            "ResolveClassByName",
            "The compiler-qualified C++ name resolves to its class."
        );
        Verify(
            Specialization != nullptr &&
            Specialization->GetPath() == "/Script/Tests::Tests.StartupInfrastructureTest.FTestEngineSpecialization" &&
            Specialization->GetOwningModule() == "Tests_Tests" &&
            Registry.ResolveClass<FTestEngineBase>(Specialization->GetPath()) == Specialization &&
            Registry.ResolveClass<FTestEngineSubclass>(Specialization->GetPath()) == Specialization,
            "ResolveClassTypedAcceptsDeepDescendant",
            "Canonical paths use Project::Module, and typed resolution accepts a descendant several levels below the required base."
        );
        Verify(
            Base != nullptr && Derived != nullptr &&
            Registry.ResolveClass<FTestEngineBase>(Derived->GetPath()) == Derived,
            "ResolveClassTypedAcceptsSubclass",
            "Typed resolution accepts a descendant of the requested base."
        );
        Verify(
            Other != nullptr && Registry.ResolveClass<FTestEngineBase>(Other->GetPath()) == nullptr,
            "ResolveClassTypedRejectsUnrelated",
            "Typed resolution rejects a class unrelated to the requested base."
        );
        Verify(
            Registry.ResolveClass(FString("")) == nullptr,
            "ResolveClassEmpty",
            "An empty identity does not resolve."
        );

        FReflectionRegistry& Types = FReflectionRegistry::Get();
        const ETypeRegistrationResult NamespacedRegistration =
            Types.RegisterType<FTestNamespacedValue>("Tests_Tests", ETypeKind::Struct);
        const FTypeInfo* NamespacedType = Types.FindType<FTestNamespacedValue>();
        Verify(
            (NamespacedRegistration == ETypeRegistrationResult::Registered ||
             NamespacedRegistration == ETypeRegistrationResult::AlreadyRegistered) &&
            NamespacedType != nullptr &&
            NamespacedType->Path == "/Script/Tests::Tests.StartupInfrastructureTest.FTestNamespacedValue" &&
            Types.FindTypeByPath(NamespacedType->Path) == NamespacedType,
            "CanonicalNamespacedTypePath",
            "The canonical path keeps the module and C++ namespace as separate segments."
        );
    }

    // 3. Typed construction from a class handle.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        const FClassInfo* Derived = Registry.FindClass(FTestEngineSubclass::StaticClassName());
        const FClassInfo* Other = Registry.FindClass(FTestOtherEngine::StaticClassName());

        FTestEngineBase* Outer = NewObject<FTestEngineBase>();
        Verify(Outer != nullptr, "StartupOuterCreated", "The test owner was constructed.");

        FTestEngineBase* AsBase = NewObject<FTestEngineBase>(Outer, Derived);
        Verify(
            AsBase != nullptr && AsBase->GetClass() == Derived && AsBase->IsA<FTestEngineSubclass>(),
            "NewObjectByClass",
            "NewObject<T>(Outer, Class) constructs the concrete class through the typed base."
        );
        Verify(
            NewObject<FTestEngineBase>(Outer, Other) == nullptr,
            "NewObjectByClassRejectsMismatch",
            "NewObject<T>(Outer, Class) rejects a class unrelated to T."
        );

        const FClassInfo* InvalidClassHandle = reinterpret_cast<const FClassInfo*>(std::uintptr_t{ 1 });
        Verify(
            NewObject<FTestEngineBase>(Outer, InvalidClassHandle) == nullptr,
            "NewObjectByClassRejectsInvalidHandle",
            "Typed construction rejects an invalid class handle without dereferencing it."
        );

        Verify(
            Cast<FTestEngineSubclass>(AsBase) == static_cast<FTestEngineSubclass*>(AsBase),
            "CastFromBasePointerToDerived",
            "A reflected class cast works when the source is typed as an ancestor."
        );
        FTestOtherEngine* OtherObject = NewObject<FTestOtherEngine>(Outer);
        Verify(
            Cast<FTestEngineSubclass>(OtherObject) == nullptr,
            "CastRejectsUnrelatedClass",
            "A reflected class cast returns null for an unrelated runtime class."
        );

        Destroy(OtherObject);
        Destroy(AsBase);
        Destroy(Outer);
    }

    // 4. Record round-trip preserves the concrete class and both payload levels.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        const FClassInfo* Derived = Registry.FindClass(FTestEngineSubclass::StaticClassName());

        FTestEngineBase* Outer = NewObject<FTestEngineBase>();
        FTestEngineSubclass* Source = NewObject<FTestEngineSubclass>(Outer);
        Source->BaseValue = 42;
        Source->DerivedValue = 99;
        Source->Ratio = 2.5f;

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            const bool bSaved = SaveObject(Writer, Source);
            Verify(
                bSaved && !Writer.IsError() && Writer.GetPosition() == Bytes.Num(),
                "ObjectSave",
                "SaveObject wrote a complete record."
            );
        }

        FTestEngineBase* Loaded = nullptr;
        {
            FMemoryReader Reader(Bytes);
            const bool bLoaded = LoadObject<FTestEngineBase>(Reader, Loaded, Outer);
            FTestEngineSubclass* Concrete = Loaded ? static_cast<FTestEngineSubclass*>(Loaded) : nullptr;

            Verify(
                bLoaded && Loaded != nullptr,
                "ObjectLoad",
                "LoadObject constructed the recorded class."
            );
            Verify(
                Loaded != nullptr && Loaded->GetClass() == Derived &&
                Concrete != nullptr &&
                Concrete->BaseValue == 42 &&
                Concrete->DerivedValue == 99 &&
                Concrete->Ratio == 2.5f,
                "ObjectRoundTrip",
                "The concrete class and both base and derived payload fields round-trip."
            );
            Verify(
                Reader.IsAtEnd(),
                "ObjectRecordConsumed",
                "Loading consumed the whole record."
            );
        }

        Destroy(Loaded);
        Destroy(Source);
        Destroy(Outer);
    }

    // 5. An unknown class path fails without constructing anything.
    {
        FTestEngineBase* Outer = NewObject<FTestEngineBase>();

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            uint32_t Tag = ObjectRecordTag;
            uint32_t Version = ObjectRecordVersion;
            FString UnknownPath("/Script/NoSuchModule.NoSuchClass");
            Writer << Tag;
            Writer << Version;
            Writer << UnknownPath;
        }

        FTestEngineBase* Loaded = nullptr;
        FMemoryReader Reader(Bytes);
        const bool bLoaded = LoadObject<FTestEngineBase>(Reader, Loaded, Outer);
        Verify(
            !bLoaded && Loaded == nullptr && Reader.IsError(),
            "ObjectUnknownClassRejected",
            "An unknown class path fails the load and does not construct an object."
        );

        Destroy(Outer);
    }

    // 6. A class unrelated to the required base is rejected before construction.
    {
        FTestEngineBase* Outer = NewObject<FTestEngineBase>();
        FTestOtherEngine* Other = NewObject<FTestOtherEngine>(Outer);
        Other->Value = 5;

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            Verify(
                SaveObject(Writer, Other) && !Writer.IsError(),
                "ObjectSaveUnrelated",
                "An unrelated class saves successfully."
            );
        }

        FTestEngineBase* Loaded = nullptr;
        FMemoryReader Reader(Bytes);
        const bool bLoaded = LoadObject<FTestEngineBase>(Reader, Loaded, Outer);
        Verify(
            !bLoaded && Loaded == nullptr,
            "ObjectBaseMismatchRejected",
            "A class unrelated to the required base is rejected."
        );

        Destroy(Other);
        Destroy(Outer);
    }

    // 7. The configuration-wins policy: a save naming a different class is rejected.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        const FClassInfo* Base = Registry.FindClass(FTestEngineBase::StaticClassName());

        FTestEngineBase* Outer = NewObject<FTestEngineBase>();
        FTestEngineSubclass* Source = NewObject<FTestEngineSubclass>(Outer);

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            Verify(
                SaveObject(Writer, Source) && !Writer.IsError(),
                "ObjectSaveConfiguredClass",
                "A derived engine class saves successfully."
            );
        }

        FTestEngineBase* Loaded = nullptr;
        FMemoryReader Reader(Bytes);
        const bool bLoaded = LoadObject<FTestEngineBase>(Reader, Loaded, Outer, Base);
        Verify(
            !bLoaded && Loaded == nullptr,
            "ObjectExactClassMismatchRejected",
            "A stored class that differs from the configured exact class is rejected."
        );

        Destroy(Source);
        Destroy(Outer);
    }

    // 8. Required class handles are non-owning and must be validated before use.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        FTestEngineBase* Outer = NewObject<FTestEngineBase>();
        FTestEngineSubclass* Source = NewObject<FTestEngineSubclass>(Outer);

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            Verify(
                SaveObject(Writer, Source) && !Writer.IsError(),
                "ObjectSaveForInvalidClassHandle",
                "A valid object record is available for stale-handle validation."
            );
        }

        const FClassInfo* InvalidClassHandle =
            reinterpret_cast<const FClassInfo*>(std::uintptr_t{ 1 });

        RObject* UntypedLoaded = nullptr;
        FMemoryReader BaseReader(Bytes);
        const bool bBaseLoaded = LoadObject(
            BaseReader, UntypedLoaded, Outer, InvalidClassHandle, nullptr);
        Verify(
            !bBaseLoaded && UntypedLoaded == nullptr && BaseReader.IsError(),
            "ObjectLoadRejectsInvalidBaseHandle",
            "The untyped LoadObject overload rejects an unregistered required-base handle without dereferencing it."
        );

        FTestEngineBase* Loaded = nullptr;
        FMemoryReader ExactReader(Bytes);
        const bool bExactLoaded = LoadObject<FTestEngineBase>(
            ExactReader, Loaded, Outer, InvalidClassHandle);
        Verify(
            !bExactLoaded && Loaded == nullptr && ExactReader.IsError(),
            "ObjectLoadRejectsInvalidExactHandle",
            "The typed LoadObject overload rejects an unregistered exact-class handle without dereferencing it."
        );

        Verify(
            Registry.IsRegisteredClass(Source->GetClass()),
            "ObjectRegistryRecognizesLiveClassHandle",
            "The registry recognizes a live class descriptor."
        );

        Destroy(Source);
        Destroy(Outer);
    }

    // 9. An unsupported record version is rejected instead of being guessed at.
    {
        FTestEngineBase* Outer = NewObject<FTestEngineBase>();

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            uint32_t Tag = ObjectRecordTag;
            uint32_t Version = ObjectRecordVersion + 1;
            FString ClassPath = Outer->GetClass()->GetPath();
            Writer << Tag;
            Writer << Version;
            Writer << ClassPath;
        }

        FTestEngineBase* Loaded = nullptr;
        FMemoryReader Reader(Bytes);
        const bool bLoaded = LoadObject<FTestEngineBase>(Reader, Loaded, Outer);
        Verify(
            !bLoaded && Loaded == nullptr && Reader.IsError(),
            "ObjectVersionRejected",
            "An unsupported record version fails the load."
        );

        Destroy(Outer);
    }

    // 10. Complete-object pointer convention: reflection accessors receive the most-derived
    //    address even when RObject is not the first base.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        Verify(
            Registry.FindClass(FTestOffsetEngine::StaticClassName()) != nullptr,
            "OffsetClassRegistered",
            "The multiple-inheritance fixture is registered."
        );

        FTestOffsetEngine* Complete = NewObject<FTestOffsetEngine>();
        RObject* AsObject = static_cast<RObject*>(Complete);
        Verify(
            Complete != nullptr && AsObject != nullptr &&
            reinterpret_cast<const void*>(AsObject) != static_cast<const void*>(Complete),
            "OffsetObjectBaseNotFirst",
            "Converting to RObject* adjusts away from the complete-object address."
        );
        Verify(
            AsObject != nullptr &&
            AsObject->GetReflectionAddress() == static_cast<void*>(Complete),
            "OffsetObjectReflectionAddress",
            "GetReflectionAddress() recovers the complete-object address from the RObject base."
        );
        Verify(
            Cast<FTestOffsetEngine>(AsObject) == Complete,
            "OffsetClassCastAdjustsPointer",
            "A reflected cast adjusts from a non-first RObject base to the complete derived object."
        );

        const FPropertyInfo Reference =
            MakeEngineReference<FTestReferenceHolder, &FTestReferenceHolder::Engine>("Engine");
        FTestReferenceHolder Holder;
        Holder.Engine = Complete;
        Verify(
            Reference.ResolveReference != nullptr &&
            Reference.ResolveReference(&Holder) == static_cast<void*>(AsObject),
            "OffsetReferenceAdjustment",
            "A reference accessor stores the canonical RObject subobject handle."
        );

        Destroy(Complete);
    }

    // 11. Arrays record save and load capabilities separately. A non-default-constructible
    //     element can be written but not reconstructed into an empty destination.
    {
        FReflectionRegistry& Registry = FReflectionRegistry::Get();

        FTypeInfo ElementInfo;
        ElementInfo.Name = QualifiedTypeName<FTestSaveOnlyElement>();
        ElementInfo.OwningModule = "Tests_Tests";
        ElementInfo.Kind = ETypeKind::Struct;
        ElementInfo.Size = sizeof(FTestSaveOnlyElement);
        ElementInfo.Alignment = alignof(FTestSaveOnlyElement);
        ElementInfo.Operations = TTypeOperationsFor<FTestSaveOnlyElement>::Make();
        ElementInfo.Properties.Add(
            MakeProperty<FTestSaveOnlyElement, &FTestSaveOnlyElement::Value>("Value"));
        Verify(
            Registry.RegisterType(ElementInfo) == ETypeRegistrationResult::Registered,
            "ArraySaveOnlyElementRegistered",
            "The non-default-constructible array element type is registered."
        );

        FTypeInfo HolderInfo;
        HolderInfo.Name = QualifiedTypeName<FTestSaveOnlyArrayHolder>();
        HolderInfo.OwningModule = "Tests_Tests";
        HolderInfo.Kind = ETypeKind::Struct;
        HolderInfo.Size = sizeof(FTestSaveOnlyArrayHolder);
        HolderInfo.Alignment = alignof(FTestSaveOnlyArrayHolder);
        HolderInfo.Operations = TTypeOperationsFor<FTestSaveOnlyArrayHolder>::Make();
        HolderInfo.Properties.Add(
            MakeProperty<FTestSaveOnlyArrayHolder, &FTestSaveOnlyArrayHolder::Items>("Items"));
        Verify(
            Registry.RegisterType(HolderInfo) == ETypeRegistrationResult::Registered,
            "ArraySaveOnlyHolderRegistered",
            "The array's owner is registered."
        );

        FTypeInfo MapHolderInfo;
        MapHolderInfo.Name = QualifiedTypeName<FTestSaveOnlyMapHolder>();
        MapHolderInfo.OwningModule = "Tests_Tests";
        MapHolderInfo.Kind = ETypeKind::Struct;
        MapHolderInfo.Size = sizeof(FTestSaveOnlyMapHolder);
        MapHolderInfo.Alignment = alignof(FTestSaveOnlyMapHolder);
        MapHolderInfo.Operations = TTypeOperationsFor<FTestSaveOnlyMapHolder>::Make();
        MapHolderInfo.Properties.Add(
            MakeProperty<FTestSaveOnlyMapHolder, &FTestSaveOnlyMapHolder::Items>("Items"));
        Verify(
            Registry.RegisterType(MapHolderInfo) == ETypeRegistrationResult::Registered,
            "MapSaveOnlyHolderRegistered",
            "The map owner with a non-default-constructible mapped value is registered."
        );

        const FTypeInfo* MapHolderType = Registry.FindType<FTestSaveOnlyMapHolder>();
        const FPropertyInfo* MapItems = MapHolderType ? MapHolderType->FindProperty("Items") : nullptr;
        Verify(
            MapItems != nullptr && MapItems->Map.CanSave() && !MapItems->Map.CanLoad(),
            "MapSaveOnlyCapabilities",
            "A map whose mapped value cannot be default-constructed reports save-only capability."
        );

        const FTypeInfo* HolderType = Registry.FindType<FTestSaveOnlyArrayHolder>();
        const FPropertyInfo* Items = HolderType ? HolderType->FindProperty("Items") : nullptr;
        Verify(
            Items != nullptr && Items->Array.CanSave() && !Items->Array.CanLoad(),
            "ArraySaveOnlyCapabilities",
            "An array whose element has no default constructor reports save-only capability."
        );

        FTestSaveOnlyArrayHolder Source;
        Source.Items.Add(FTestSaveOnlyElement(5));
        Source.Items.Add(FTestSaveOnlyElement(9));

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            Verify(
                SerializeReflected(Writer, Source) && !Writer.IsError(),
                "ArraySaveOnlyWrites",
                "A save-only array still serializes its existing elements."
            );
        }

        FTestSaveOnlyArrayHolder Destination;
        FMemoryReader Reader(Bytes);
        Verify(
            !SerializeReflected(Reader, Destination) &&
            Reader.IsError() &&
            Destination.Items.IsEmpty(),
            "ArraySaveOnlyLoadRejected",
            "Loading a save-only array is rejected before the destination is modified."
        );
    }

    // 12. A failed module-scope release must be non-mutating when another scope owns an
    //     instance of one of the module's classes.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        const FString ExternalModuleName("ExternalLifetimeTest");
        RObject* ModulePackage = Registry.GetModulePackage("Tests_Tests");
        const bool bExternalPackageRegistered = Registry.RegisterModulePackage(
            ExternalModuleName, FString("/Tests/ExternalLifetimeTest"));
        RObject* ExternalPackage = Registry.GetModulePackage(ExternalModuleName);
        FTestEngineBase* ExternallyOwned = NewObject<FTestEngineBase>(ExternalPackage);

        const bool bReleased = Registry.ReleaseModuleObjects("Tests_Tests");
        Verify(
            ModulePackage != nullptr && bExternalPackageRegistered &&
            ExternalPackage != nullptr && ExternallyOwned != nullptr &&
            !bReleased &&
            Registry.GetModulePackage("Tests_Tests") == ModulePackage &&
            Registry.FindClass(FTestEngineBase::StaticClassName()) != nullptr &&
            ExternallyOwned->GetClass() == Registry.FindClass(FTestEngineBase::StaticClassName()),
            "ModulePackageReleaseIsAtomic",
            "A foreign-owned instance blocks release without destroying the module package or its class metadata."
        );

        Destroy(ExternallyOwned);
        const bool bExternalPackageReleased = Registry.ReleaseModuleObjects(ExternalModuleName);
        const bool bExternalPackageMetadataRemoved =
            FReflectionRegistry::Get().UnregisterModulePackages(ExternalModuleName);
        Verify(
            bExternalPackageReleased && bExternalPackageMetadataRemoved,
            "ExternalLifetimePackageReleased",
            "The temporary external package and its namespace contribution are released after its child is destroyed."
        );
    }

    // 13. Object graph serialization constructs the complete identity table before
    //     reading payloads, preserving forward/cyclic references and nested Outer ownership.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        RObject* SourceOwner = NewObject<FTestEngineBase>();
        FTestGraphNode* Root = NewObject<FTestGraphNode>(SourceOwner);
        FTestGraphNode* First = NewObject<FTestGraphNode>(Root);
        FTestGraphNode* Second = NewObject<FTestGraphNode>(First);
        Root->First = First;
        Root->Second = Second; // forward reference: Second is discovered through First too.
        First->First = Second;
        Second->First = Root;   // cycle back to the root.
        Root->Value = 10;
        First->Value = 20;
        Second->Value = 30;

        const FString RootID = Root->GetPersistentID();
        const FString FirstID = First->GetPersistentID();
        const FString SecondID = Second->GetPersistentID();
        TArray<uint8_t> Bytes;
        bool bSaved = false;
        {
            FMemoryWriter Writer(Bytes);
            bSaved = SaveObjectGraph(Writer, Root) &&
                !Writer.IsError() && Writer.GetPosition() == Bytes.Num();
        }
        Verify(
            bSaved,
            "ObjectGraphSave",
            "The graph writer discovers and writes each reachable object exactly once."
        );

        Destroy(Root);
        Verify(
            Registry.FindObjectByPersistentID(RootID) == nullptr &&
            Registry.FindObjectByPersistentID(FirstID) == nullptr &&
            Registry.FindObjectByPersistentID(SecondID) == nullptr,
            "ObjectGraphSourceReleased",
            "The source graph is fully destroyed before its persistent identities are restored."
        );

        RObject* DestinationOwner = NewObject<FTestEngineBase>();
        FTestGraphNode* LoadedRoot = nullptr;
        bool bLoaded = false;
        {
            FMemoryReader Reader(Bytes);
            bLoaded = LoadObjectGraph<FTestGraphNode>(Reader, LoadedRoot, DestinationOwner) &&
                !Reader.IsError() && Reader.IsAtEnd();
        }
        auto* LoadedFirst = LoadedRoot
            ? static_cast<FTestGraphNode*>(LoadedRoot->First) : nullptr;
        auto* LoadedSecond = LoadedRoot
            ? static_cast<FTestGraphNode*>(LoadedRoot->Second) : nullptr;
        Verify(
            bLoaded && LoadedRoot && LoadedFirst && LoadedSecond &&
            LoadedRoot->Value == 10 && LoadedFirst->Value == 20 &&
            LoadedSecond->Value == 30,
            "ObjectGraphRoundTrip",
            "All graph members are reconstructed with their payload values."
        );
        Verify(
            LoadedFirst && LoadedSecond &&
            LoadedFirst->First == LoadedSecond &&
            LoadedSecond->First == LoadedRoot &&
            LoadedRoot->Second == LoadedSecond,
            "ObjectGraphForwardAndCyclicReferences",
            "Forward references and a cycle back to the root resolve to the reconstructed instances."
        );
        Verify(
            LoadedRoot && LoadedFirst && LoadedSecond &&
            LoadedRoot->GetOuter() == DestinationOwner &&
            LoadedFirst->GetOuter() == LoadedRoot &&
            LoadedSecond->GetOuter() == LoadedFirst,
            "ObjectGraphOuterRestoration",
            "The caller supplies the root Outer while nested Outer relationships are restored from graph identity."
        );

        Destroy(LoadedRoot);
        Destroy(DestinationOwner);
    }

    // 14. A payload failure rolls back every graph member and its persistent-ID registration.
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        RObject* SourceOwner = NewObject<FTestEngineBase>();
        FTestGraphNode* Root = NewObject<FTestGraphNode>(SourceOwner);
        FTestGraphNode* Child = NewObject<FTestGraphNode>(Root);
        Root->First = Child;
        Child->First = Root;
        const FString RootID = Root->GetPersistentID();
        const FString ChildID = Child->GetPersistentID();

        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            Verify(
                SaveObjectGraph(Writer, Root) && !Writer.IsError(),
                "ObjectGraphFailureFixtureSaved",
                "A cyclic graph is available for the failed-load cleanup test."
            );
        }
        Destroy(Root);

        RObject* DestinationOwner = NewObject<FTestEngineBase>();
        FTestGraphNode* LoadedRoot = nullptr;
        FTestGraphNode::bThrowOnLoad = true;
        bool bLoaded = false;
        {
            FMemoryReader Reader(Bytes);
            bLoaded = LoadObjectGraph<FTestGraphNode>(Reader, LoadedRoot, DestinationOwner);
        }
        FTestGraphNode::bThrowOnLoad = false;

        Verify(
            !bLoaded && LoadedRoot == nullptr,
            "ObjectGraphPayloadFailureRejected",
            "An exception during payload deserialization fails the graph load."
        );
        Verify(
            Registry.FindObjectByPersistentID(RootID) == nullptr &&
            Registry.FindObjectByPersistentID(ChildID) == nullptr &&
            DestinationOwner->GetChildren().IsEmpty(),
            "ObjectGraphPayloadFailureRollback",
            "Failed loading destroys all graph-created objects and removes their restored identities."
        );

        Destroy(DestinationOwner);
    }

    // 15. Unsupported graph versions are rejected before any object construction.
    {
        RObject* Outer = NewObject<FTestEngineBase>();
        TArray<uint8_t> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            uint32_t Tag = 0x46524754u; // TGRF
            uint32_t Version = 3;
            uint32_t Count = 1;
            Writer << Tag;
            Writer << Version;
            Writer << Count;
        }

        RObject* Loaded = nullptr;
        FMemoryReader Reader(Bytes);
        const bool bLoaded = LoadObjectGraph(Reader, Loaded, Outer);
        Verify(
            !bLoaded && Loaded == nullptr && Reader.IsError() &&
            Outer->GetChildren().IsEmpty(),
            "ObjectGraphUnsupportedVersionRejected",
            "An unsupported graph envelope is rejected before constructing graph objects."
        );
        Destroy(Outer);
    }

    // 12. The container's advertised limit is part of its contract, not an aspiration.
    {
        Verify(
            TArray<int32_t>::MaxSize == 2147483647 &&
            TArray<int32_t>().IsFull() == false,
            "ArraySizeContract",
            "TArray exposes its int32_t element limit and reports a fresh array as not full."
        );
    }
}
