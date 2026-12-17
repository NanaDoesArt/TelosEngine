#include "Tests.h"
#include "AllocatorProbe.h"
#include "Core.h"
#include "Engine/Engine.h"
#include "Object/Object.h"
#include "Templates/WeakObjectPtr.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include <stdexcept>
#include <utility>
#include <cstdlib>
#include <cstring>
#include "InterfaceTest.h"
#include "ReflectionTests.h"
#include "FunctionReflectionTests.h"
#include "FunctionReflectionShared.h"
#include "StartupInfrastructureTests.h"
#include "ReflectionRegistry.h"
#include "Serialization.h"

class RTestsShutdownEngine final : public REngine
{
    RCLASS_LEGACY(RTestsShutdownEngine)
public:
    void Init() override
    {
        // Tests run during module startup. Request exit immediately after the boot
        // graph finishes loading so Launch exercises its normal process shutdown path.
        RequestExit();
    }
};

REGISTER_OBJECT_CLASS(RTestsShutdownEngine)
REGISTER_OBJECT_CLASS(FSharedFunctionObject)

namespace
{
    void VerifyCheck(bool bCondition, const char* TestName, const char* Detail)
    {
        if (!bCondition)
        {
            TELOS_LOG(LogCore, Fatal, "[CoreTests] FAILED ({}): {}", TestName, Detail);
            std::abort();
        }
        TELOS_LOG(LogCore, Info, "[CoreTests] PASSED ({}): {}", TestName, Detail);
    }

    class FTestLeafEntity : public RObject
    {
        RCLASS_LEGACY(FTestLeafEntity)
    public:
        FTestLeafEntity() = default;

        // RObject::operator new/delete are protected so only the registry can construct objects.
        // A hand-written registration still needs a factory, and a member of the derived class
        // is allowed to call them.
        static RObject* MakeInstance() { return new FTestLeafEntity(); }
        static void DeleteInstance(RObject* Ptr) { delete static_cast<FTestLeafEntity*>(Ptr); }
    };

    // Exercises nested NewObject<T>() inside an object's constructor. The object being built is
    // the construction site, so the child is owned by it without any special syntax.
    class FNestedConstructorEntity : public RObject
    {
        RCLASS_LEGACY(FNestedConstructorEntity)
    public:
        FNestedConstructorEntity()
        {
            // The construction site is this object, so NewObject<T>() parents the child to it.
            NestedChild = NewObject<FTestLeafEntity>();
        }

        FTestLeafEntity* NestedChild = nullptr;
    };

    class FThrowingCdoTest : public RObject
    {
    public:
        using Super = RObject;
        using ThisClass = FThrowingCdoTest;
        static const char* StaticClassName() { return "FThrowingCdoTest"; }
        const char* GetClassName() const override { return "FThrowingCdoTest"; }

        FThrowingCdoTest()
        {
            throw std::runtime_error("Simulated CDO constructor failure");
        }
    };
    
    // Interfaces are plain abstract classes. RINTERFACE gives one a name the registry can compare;
    // RIMPLEMENTS on the implementing class makes Cast<TInterface>() possible.
    class ITestSensor
    {
    public:
        RINTERFACE_LEGACY(ITestSensor)
        virtual ~ITestSensor() = default;
        virtual int32_t Reading() const = 0;
    };

    class ITestNamed
    {
    public:
        RINTERFACE_LEGACY(ITestNamed)
        virtual ~ITestNamed() = default;
        virtual const char* Label() const = 0;
    };

    class FTestDevice : public RObject, public ITestSensor, public ITestNamed
    {
        RCLASS_LEGACY(FTestDevice)
        RIMPLEMENTS(ITestSensor, ITestNamed)
    public:
        int32_t Reading() const override { return 77; }
        const char* Label() const override { return "device"; }
    };

    // No RIMPLEMENTS: the parent's list is inherited, and the cast still resolves.
    class FTestDeviceChild : public FTestDevice
    {
        RCLASS_LEGACY(FTestDeviceChild)
    public:
        int32_t Reading() const override { return 88; }
    };
    
    // Three-level class chain. The middle class adds nothing; the leaf adds an interface of its
    // own while its RIMPLEMENTS *shadows* the parent's list, to prove the parent's interfaces stay
    // reachable through the class chain.
    class ITestSolid
    {
    public:
        RINTERFACE_LEGACY(ITestSolid)
        virtual ~ITestSolid() = default;
        virtual const char* Solid() const = 0;
    };

    class FTestVehicle : public RObject, public ITestSensor
    {
        RCLASS_LEGACY(FTestVehicle)
        RIMPLEMENTS(ITestSensor)
    public:
        int32_t Reading() const override { return 1; }
        virtual const char* Kind() const { return "vehicle"; }
    };

    class FTestCar : public FTestVehicle
    {
        RCLASS_LEGACY(FTestCar)
    public:
        const char* Kind() const override { return "car"; }
    };

    class FTestSportsCar : public FTestCar, public ITestSolid
    {
        RCLASS_LEGACY(FTestSportsCar)
        RIMPLEMENTS(ITestSolid)
    public:
        int32_t Reading() const override { return 3; }
        const char* Solid() const override { return "sports"; }
        const char* Kind() const override { return "sports car"; }
    };

    // Two interfaces with the same simple name in different namespaces. The registry key is the
    // compiler's qualified name, so one class can implement both and each cast reaches its own
    // subobject. With simple names the second interface was silently dropped as a "duplicate"
    // and Cast<Editor::IInteractable> handed back the Gameplay subobject.
    namespace Gameplay
    {
        class IInteractable
        {
        public:
            RINTERFACE_LEGACY(IInteractable)
            virtual ~IInteractable() = default;
            virtual const char* Touch() const = 0;
        };
    }

    namespace Editor
    {
        class IInteractable
        {
        public:
            RINTERFACE_LEGACY(IInteractable)
            virtual ~IInteractable() = default;
            virtual const char* Gizmo() const = 0;
        };
    }

    class FTestDualNamed :
        public RObject,
        public Gameplay::IInteractable,
        public Editor::IInteractable
    {
        RCLASS_LEGACY(FTestDualNamed)
        RIMPLEMENTS(Gameplay::IInteractable, Editor::IInteractable)
    public:
        const char* Touch() const override { return "gameplay"; }
        const char* Gizmo() const override { return "editor"; }
    };

    // The smallest hierarchy that can prove a base class refuses to unregister while a subclass
    // is still registered. Both belong to the test module, so the module's own unregistration
    // pass is what retries the base after the subclass is gone.
    class FTestUnloadBase : public RObject
    {
        RCLASS_LEGACY(FTestUnloadBase)
    public:
        FTestUnloadBase() = default;
    };

    class FTestUnloadDerived : public FTestUnloadBase
    {
        RCLASS_LEGACY(FTestUnloadDerived)
    public:
        FTestUnloadDerived() = default;
    };

    // A controllable runtime used to exercise ModuleManager's retry bookkeeping.
    // It fails one teardown callback on demand, then succeeds on the next attempt.
    class FTestModuleRuntime final : public IModuleRuntime
    {
    public:
        void FailNextLoadFor(const FString& ModuleName)
        {
            LoadModule = ModuleName;
            RetryModule = ModuleName;
            LoadAttempts = 0;
            TeardownAttempts = 0;
            bFailNextLoad = true;
            bFailNextTeardown = false;
        }

        void FailNextTeardownFor(const FString& ModuleName)
        {
            RetryModule = ModuleName;
            TeardownAttempts = 0;
            bFailNextTeardown = true;
        }

        int32_t GetLoadAttempts() const
        {
            return LoadAttempts;
        }

        int32_t GetTeardownAttempts() const
        {
            return TeardownAttempts;
        }

        bool OnModuleLoaded(const FString& ModuleName) override
        {
            if (ModuleName != LoadModule)
            {
                return true;
            }

            ++LoadAttempts;
            if (bFailNextLoad)
            {
                bFailNextLoad = false;
                return false;
            }

            return true;
        }

        bool OnModuleTeardown(
            const FString& ModuleName,
            EModuleTeardownMode) override
        {
            if (ModuleName != RetryModule)
            {
                return true;
            }

            ++TeardownAttempts;

            if (bFailNextTeardown)
            {
                bFailNextTeardown = false;
                return false;
            }

            return true;
        }

    private:
        FString LoadModule;
        FString RetryModule;
        int32_t LoadAttempts = 0;
        int32_t TeardownAttempts = 0;
        bool bFailNextLoad = false;
        bool bFailNextTeardown = false;
    };

    FTestModuleRuntime GTestModuleRuntime;

    // Explicit class ownership belongs to Tests_Tests, not to the shared class
    // declarations. Keep base classes before derived classes for readable startup order;
    // the contribution registry still retries deferred entries defensively.
    REGISTER_OBJECT_CLASS(FTestLeafEntity)
    REGISTER_OBJECT_CLASS(FNestedConstructorEntity)
    REGISTER_OBJECT_CLASS(FTestDevice)
    REGISTER_OBJECT_CLASS(FTestDeviceChild)
    REGISTER_OBJECT_CLASS(FTestVehicle)
    REGISTER_OBJECT_CLASS(FTestCar)
    REGISTER_OBJECT_CLASS(FTestSportsCar)
    REGISTER_OBJECT_CLASS(FTestDualNamed)
    REGISTER_OBJECT_CLASS(FTestUnloadBase)
    REGISTER_OBJECT_CLASS(FTestUnloadDerived)

}

class FTestsModule : public IModuleInterface
{
public:
    bool PrepareModule() override
    {
        return FModuleManager::Get().RegisterRuntime(
            TELOS_CURRENT_MODULE_NAME,
            &GTestModuleRuntime
        );
    }

    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Tests] Starting Core & Object Lifecycle Test Suite...");

        FModuleManager& ModuleManager = FModuleManager::Get();
        VerifyCheck(
            ModuleManager.IsModuleLoaded("Engine_Launch") &&
            ModuleManager.GetModuleLifetimePolicy("Engine_Launch") == EModuleLifetimePolicy::Resident,
            "BuiltInLaunchModuleLoaded",
            "The executable's baked Launch module was initialized through its built-in API table and is resident."
        );

        // Cross-module allocation: operator new runs in Tests_Tests while operator
        // delete runs in the separate AllocatorProbe DLL. Both must use Core's shared heap.
        {
            int32_t DestroyCount = 0;
            FAllocatorProbeObject* Raw = new FAllocatorProbeObject(&DestroyCount);
            DestroyRawObjectInProbeModule(Raw);
            VerifyCheck(
                DestroyCount == 1,
                "CrossModuleRawAllocationReleased",
                "An object allocated in Tests_Tests was deleted in AllocatorProbe exactly once."
            );
        }

        // Cross-module shared ownership: allocate the shared object in Tests_Tests,
        // transfer its handle to AllocatorProbe, and release the final reference there.
        {
            int32_t DestroyCount = 0;
            TSharedPtr<FAllocatorProbeObject> Shared = MakeShared<FAllocatorProbeObject>(&DestroyCount);
            VerifyCheck(
                Shared.IsValid() && Shared.GetSharedReferenceCount() == 1,
                "CrossModuleSharedPointerCreated",
                "The Tests module created the sole shared owner."
            );

            ReleaseSharedPointerInProbeModule(std::move(Shared));
            VerifyCheck(
                !Shared.IsValid() && DestroyCount == 1,
                "CrossModuleSharedPointerReleased",
                "The probe module released the transferred handle and the object was destroyed exactly once."
            );
        }
        // A provider cannot be unloaded while its dependent is still mapped.
        // Tests_Tests declares Tests_AllocatorProbe as a native dependency, and
        // this assertion runs from Tests_Tests::StartupModule() itself.
        const bool bProviderUnloaded = ModuleManager.UnloadModule("Tests_AllocatorProbe");
        VerifyCheck(
            !bProviderUnloaded && ModuleManager.IsModuleLoaded("Tests_AllocatorProbe"),
            "ModuleDependencyUnloadBlocked",
            "A provider remains loaded when a dependent module is still starting."
        );

        FObjectRegistry& Registry = FObjectRegistry::Get();

        // 0. Serialization archives: portable scalar encoding, strings, and bounds checks
        {
            TArray<uint8_t> Bytes;
            int32_t SourceSigned = -1234567;
            uint64_t SourceUnsigned = 0xFEDCBA9876543210ull;
            float SourceFloat = -123.5f;
            bool SourceBool = true;
            FString SourceString("Telos serialization");

            {
                FMemoryWriter Writer(Bytes);
                Writer << SourceSigned;
                Writer << SourceUnsigned;
                Writer << SourceFloat;
                Writer << SourceBool;
                Writer << SourceString;
                VerifyCheck(!Writer.IsError() && Writer.GetPosition() == Bytes.Num(),
                    "SerializationWrite", "Memory archive wrote all values without an error.");
            }

            int32_t LoadedSigned = 0;
            uint64_t LoadedUnsigned = 0;
            float LoadedFloat = 0.0f;
            bool LoadedBool = false;
            FString LoadedString;

            {
                FMemoryReader Reader(Bytes);
                Reader << LoadedSigned;
                Reader << LoadedUnsigned;
                Reader << LoadedFloat;
                Reader << LoadedBool;
                Reader << LoadedString;

                VerifyCheck(
                    !Reader.IsError() && Reader.IsAtEnd() &&
                    LoadedSigned == SourceSigned &&
                    LoadedUnsigned == SourceUnsigned &&
                    LoadedFloat == SourceFloat &&
                    LoadedBool == SourceBool &&
                    LoadedString == SourceString,
                    "SerializationRoundTrip",
                    "Signed and unsigned integers, floating point, bool, and FString round-trip."
                );
            }

            // A length-prefixed string is not a C string: embedded null bytes are payload.
            {
                const char Embedded[] = { 'A', '\0', 'B' };
                FString SourceWithNull(Embedded, 3);
                TArray<uint8_t> StringBytes;
                {
                    FMemoryWriter StringWriter(StringBytes);
                    StringWriter << SourceWithNull;
                    VerifyCheck(
                        !StringWriter.IsError(),
                        "SerializationEmbeddedNullWrite",
                        "A string containing a null byte writes without an error."
                    );
                }

                FString LoadedWithNull;
                {
                    FMemoryReader StringReader(StringBytes);
                    StringReader << LoadedWithNull;
                    VerifyCheck(
                        !StringReader.IsError() && StringReader.IsAtEnd() &&
                        LoadedWithNull.Len() == 3 &&
                        LoadedWithNull == SourceWithNull,
                        "SerializationEmbeddedNullRoundTrip",
                        "The length prefix preserves embedded null bytes instead of truncating."
                    );
                }
            }

            TArray<uint8_t> TruncatedBytes;
            TruncatedBytes.Add(0x42);
            FMemoryReader TruncatedReader(TruncatedBytes);
            uint32_t UnchangedValue = 0xAABBCCDDu;
            TruncatedReader << UnchangedValue;
            VerifyCheck(
                TruncatedReader.IsError() && UnchangedValue == 0xAABBCCDDu,
                "SerializationBoundsCheck",
                "A truncated read fails without partially modifying the destination value."
            );
        }

        // Persistent identity is independent of runtime handles and can be restored by a loader.
        {
            FTestLeafEntity* First = NewObject<FTestLeafEntity>();
            FTestLeafEntity* Second = NewObject<FTestLeafEntity>();
            const FString FirstID = First ? First->GetPersistentID() : FString();
            const FString SecondID = Second ? Second->GetPersistentID() : FString();

            VerifyCheck(
                First && Second && !FirstID.IsEmpty() && !SecondID.IsEmpty() &&
                FirstID != SecondID &&
                Registry.FindObjectByPersistentID(FirstID) == First,
                "PersistentObjectIdentity",
                "New objects receive distinct persistent IDs that resolve independently of runtime IDs."
            );

            const FString RestoredID("00112233445566778899aabbccddeeff");
            VerifyCheck(
                First && Registry.RestorePersistentID(First, RestoredID) &&
                Registry.FindObjectByPersistentID(RestoredID) == First &&
                Registry.FindObjectByPersistentID(FirstID) == nullptr,
                "PersistentObjectIdentityRestore",
                "A loader can restore a saved identity and the old generated identity stops resolving."
            );

            VerifyCheck(
                Second && !Registry.RestorePersistentID(Second, RestoredID) &&
                Registry.FindObjectByPersistentID(RestoredID) == First,
                "PersistentObjectIdentityCollision",
                "Restoring an identity already owned by another live object is rejected without mutation."
            );

            Destroy(First);
            Destroy(Second);
            VerifyCheck(
                Registry.FindObjectByPersistentID(RestoredID) == nullptr &&
                Registry.FindObjectByPersistentID(SecondID) == nullptr,
                "PersistentObjectIdentityUnregister",
                "Destroying objects removes their persistent identities from the resolver."
            );
        }

        // 1. Startup Creation & Weak-Pointer Invalidation
        {
            FTestLeafEntity* Temp = NewObject<FTestLeafEntity>();
            VerifyCheck(Temp != nullptr, "StartupCreation", "NewObject<FTestLeafEntity>() succeeded in StartupModule().");

            TWeakObjectPtr<FTestLeafEntity> WeakTemp = Temp;
            VerifyCheck(WeakTemp.IsValid() && WeakTemp.Get() == Temp, "WeakPtrValid", "TWeakObjectPtr resolves live object.");

            Destroy(Temp);
            VerifyCheck(!WeakTemp.IsValid() && WeakTemp.Get() == nullptr, "WeakPtrInvalidated", "TWeakObjectPtr invalidated immediately on Destroy().");
        }

        // 2. Parent-Child Ownership & Cascade Cleanup
        {
            FTestLeafEntity* Parent = NewObject<FTestLeafEntity>();
            VerifyCheck(Parent != nullptr, "ParentCreation", "Parent creation succeeded.");

            FTestLeafEntity* Child = NewObject<FTestLeafEntity>(Parent);
            VerifyCheck(Child != nullptr && Child->GetOuter() == Parent, "ParentChildOwnership", "NewObject<T>(Parent) parented child to Parent.");
            VerifyCheck(Parent->GetChildren().Num() == 1, "ParentChildrenList", "Parent recorded 1 owned child.");

            TWeakObjectPtr<FTestLeafEntity> WeakParent = Parent;
            TWeakObjectPtr<FTestLeafEntity> WeakChild = Child;

            Destroy(Parent);
            VerifyCheck(!WeakParent.IsValid() && !WeakChild.IsValid(), "CascadeDestroy", "Destroying Parent destroyed Child and invalidated both weak pointers.");
        }

        // 3. Nested Construction Inside A Constructor (Owned By The Construction Site)
        {
            const FClassInfo* LeafClass = Registry.FindClass(FTestLeafEntity::StaticClassName());
            const FClassInfo* OuterClass = Registry.FindClass(FNestedConstructorEntity::StaticClassName());
            VerifyCheck(LeafClass != nullptr && OuterClass != nullptr, "NestedClassesRegistered", "Both nested-construction classes are registered.");

            const FClassInfo* LeafClassByPath =
                LeafClass ? Registry.FindClassByPath(LeafClass->GetPath()) : nullptr;
            VerifyCheck(
                LeafClass != nullptr &&
                LeafClassByPath == LeafClass &&
                FReflectionRegistry::Get().FindTypeByPath(LeafClass->GetPath()) == LeafClass->GetTypeInfo(),
                "ClassPathLookup",
                "The canonical reflected path resolves to the same class and type metadata."
            );

            const int32_t LeafCountBefore = LeafClass->LiveInstanceCount;
            const int32_t OuterCountBefore = OuterClass->LiveInstanceCount;

            FNestedConstructorEntity* OuterObj = NewObject<FNestedConstructorEntity>();
            VerifyCheck(OuterObj != nullptr, "NestedCtorOuter", "Outer object constructed.");
            VerifyCheck(OuterObj->NestedChild != nullptr && OuterObj->NestedChild->GetOuter() == OuterObj, "NestedCtorChild", "Child constructed inside Outer constructor via NewObject().");
            VerifyCheck(OuterObj->NestedChild->IsA<FTestLeafEntity>(), "NestedCtorExactType", "Nested child recorded exact FTestLeafEntity class rather than Outer class.");
            VerifyCheck(
                LeafClass->LiveInstanceCount == LeafCountBefore + 1 &&
                OuterClass->LiveInstanceCount == OuterCountBefore + 1,
                "NestedCtorAccounting",
                "Parent and child incremented their own class counts."
            );

            Destroy(OuterObj);
            VerifyCheck(
                LeafClass->LiveInstanceCount == LeafCountBefore &&
                OuterClass->LiveInstanceCount == OuterCountBefore,
                "NestedCtorAccountingRestored",
                "Both class counts returned to their original values."
            );
        }

        // 4. Throwing CDO Constructor Rollback & Live Count Accounting
        {
            bool bCaughtException = false;
            try
            {
                Registry.RegisterClass<FThrowingCdoTest>("Tests_Tests");
            }
            catch (const std::runtime_error&)
            {
                bCaughtException = true;
            }

            VerifyCheck(bCaughtException, "ThrowingCdoCaught", "Throwing CDO constructor exception propagated.");
            VerifyCheck(Registry.FindClass("FThrowingCdoTest") == nullptr, "ThrowingCdoRolledBack", "Failed CDO registration rolled back class metadata.");

            FTestLeafEntity* PostThrow = NewObject<FTestLeafEntity>();
            VerifyCheck(PostThrow != nullptr, "ScopedStateRestored", "Normal NewObject() works after throwing CDO rollback.");
            Destroy(PostThrow);

            int32_t LiveCount = 0;
            const bool bHasLiveInstances = Registry.HasLiveInstancesForModule("Tests_Tests", &LiveCount);
            VerifyCheck(!bHasLiveInstances && LiveCount == 0, "LiveCountRestored", "Temporary objects left no live-instance count behind.");
        }

        // 5. Duplicate Registrations: header copies are ignored, real collisions rejected
        {
            // Every module that includes a header gets its own copy of the registrar. The second
            // copy must be accepted and ignored, not treated as an error.
            const EClassRegistrationResult DuplicateResult =
                Registry.RegisterClass<RObject>("Tests_Tests");

            VerifyCheck(
                DuplicateResult == EClassRegistrationResult::AlreadyRegistered,
                "DuplicateIgnored",
                "Re-registering an identical class is accepted."
            );

            const FClassInfo* RobjectClass = Registry.FindClass("RObject");
            VerifyCheck(
                RobjectClass != nullptr && RobjectClass->GetOwningModule() != "Tests_Tests",
                "DuplicateDidNotTakeOwnership",
                "The original owner of 'RObject' kept ownership."
            );

            // Same name, different base class: two different classes fighting over one name.
            // The reflected type already exists; only the object-runtime record collides.
            const FClassInfo* LeafInfo = Registry.FindClass(FTestLeafEntity::StaticClassName());
            VerifyCheck(
                LeafInfo != nullptr && LeafInfo->GetTypeInfo() != nullptr,
                "CollisionClassHasReflectedType",
                "The registered class reports the reflected type it was built from."
            );

            const EClassRegistrationResult CollisionResult = Registry.RegisterClass(
                *LeafInfo->GetTypeInfo(),
                "FObjectScope",
                "Tests_Tests",
                &FTestLeafEntity::MakeInstance,
                &FTestLeafEntity::DeleteInstance
            );

            VerifyCheck(
                CollisionResult == EClassRegistrationResult::Failed,
                "NameCollisionRejected",
                "A same-name/different-base collision is rejected."
            );
        }

        // 6. Releasing a module's objects destroys its whole scope subtree
        {
            FTestLeafEntity* Scoped = NewObject<FTestLeafEntity>();
            VerifyCheck(Scoped != nullptr, "ScopeCreate", "Module-scoped object created.");

            TWeakObjectPtr<FTestLeafEntity> WeakScoped = Scoped;

            const bool bReleased = Registry.ReleaseModuleObjects("Tests_Tests");
            VerifyCheck(bReleased, "ScopeRelease", "Releasing the module's objects succeeded with no survivors.");
            VerifyCheck(!WeakScoped.IsValid(), "ScopeReleaseDestroyed", "Releasing the module package destroyed the object it owned.");

            const bool bPackageRestored = Registry.RegisterModulePackage("Tests_Tests", "/Tests/Tests");
            VerifyCheck(
                bPackageRestored && Registry.GetModulePackage("Tests_Tests") != nullptr,
                "TestModulePackageRestored",
                "The resident test module can restore its package root after the release contract is exercised."
            );
        }

        // 7. An object that escaped its module scope keeps the module's classes registered
        {
            const FString ForeignModuleName("Tests_EscapeHatch");
            const bool bForeignRootRegistered = Registry.RegisterModulePackage(
                ForeignModuleName, FString("/Tests/EscapeHatch"));
            RObject* ForeignRoot = Registry.GetModulePackage(ForeignModuleName);
            VerifyCheck(
                bForeignRootRegistered && ForeignRoot != nullptr,
                "EscapeRoot",
                "An explicit external package root was registered."
            );

            FTestLeafEntity* Escaped = NewObject<FTestLeafEntity>(ForeignRoot);
            VerifyCheck(
                Escaped != nullptr && Escaped->GetOuter() == ForeignRoot,
                "EscapeParented",
                "The object was parented outside its declaring module package."
            );

            const bool bReleased = Registry.ReleaseModuleObjects("Tests_Tests");
            VerifyCheck(
                !bReleased,
                "EscapeBlocksRelease",
                "ReleaseModuleObjects() refuses to release a module with an externally-owned instance."
            );

            TWeakObjectPtr<FTestLeafEntity> WeakEscaped = Escaped;
            const bool bForeignReleased = Registry.ReleaseModuleObjects(ForeignModuleName);
            const bool bForeignMetadataRemoved =
                FReflectionRegistry::Get().UnregisterModulePackages(ForeignModuleName);
            VerifyCheck(
                bForeignReleased && bForeignMetadataRemoved && !WeakEscaped.IsValid(),
                "EscapeCleanup",
                "Releasing the temporary external package destroyed the escaped object and removed its namespace contribution."
            );
        }
        
        // 8. Interfaces: RObject* -> interface* needs a real pointer adjustment
        {
            FTestDevice* Device = NewObject<FTestDevice>();
            VerifyCheck(Device != nullptr, "InterfaceDeviceCreated", "Object implementing two interfaces created.");

            ITestSensor* Sensor = Cast<ITestSensor>(Device);
            ITestNamed* Named = Cast<ITestNamed>(Device);
            VerifyCheck(Sensor != nullptr && Sensor->Reading() == 77, "InterfaceCastFirst", "Cast to the first interface resolved and dispatched.");
            VerifyCheck(Named != nullptr && std::strcmp(Named->Label(), "device") == 0, "InterfaceCastSecond", "Cast to the second interface resolved and dispatched.");
            VerifyCheck(
                static_cast<void*>(Sensor) != static_cast<void*>(Named),
                "InterfaceAddressesDiffer",
                "The two interfaces sit at different addresses, so the thunk performs a real adjustment."
            );

            RObject* AsObject = Device;
            VerifyCheck(Cast<ITestSensor>(AsObject) == Sensor, "InterfaceCastFromBase", "Casting from RObject* reaches the same interface subobject.");
            VerifyCheck(Cast<FTestDevice>(AsObject) == Device, "ClassCastStillWorks", "Class casts still work after the interface change.");

            FTestLeafEntity* Plain = NewObject<FTestLeafEntity>();
            VerifyCheck(Cast<ITestSensor>(Plain) == nullptr, "InterfaceNotImplemented", "An object without the interface casts to nullptr.");

            FTestDeviceChild* Child = NewObject<FTestDeviceChild>();
            ITestSensor* ChildSensor = Cast<ITestSensor>(Child);
            VerifyCheck(
                ChildSensor != nullptr && ChildSensor->Reading() == 88,
                "InterfaceInherited",
                "A subclass inherits its parent's interfaces and dispatches to its own override."
            );

            Destroy(Child);
            Destroy(Plain);
            Destroy(Device);
        }
        
         // 9. Subclassing RCLASS classes: class chain, virtual dispatch, interface inheritance
        {
            const FClassInfo* VehicleClass = Registry.FindClass("FTestVehicle");
            const FClassInfo* CarClass = Registry.FindClass("FTestCar");
            const FClassInfo* SportsClass = Registry.FindClass("FTestSportsCar");
            VerifyCheck(
                SportsClass != nullptr && SportsClass->SuperClass == CarClass && CarClass->SuperClass == VehicleClass,
                "ClassChainLinked",
                "Three-level class chain resolved through FClassInfo::SuperClass."
            );

            FTestSportsCar* Sports = NewObject<FTestSportsCar>();
            VerifyCheck(Sports != nullptr && std::strcmp(Sports->GetClassName(), "FTestSportsCar") == 0, "SubclassCreated", "Leaf class constructed.");

            FTestVehicle* AsVehicle = Cast<FTestVehicle>(Sports);
            FTestCar* AsCar = Cast<FTestCar>(Sports);
            VerifyCheck(
                AsVehicle != nullptr && AsCar != nullptr && AsCar == static_cast<FTestCar*>(AsVehicle),
                "UpcastThroughChain",
                "Casts to both ancestors resolve to the same subobject."
            );
            VerifyCheck(std::strcmp(AsVehicle->Kind(), "sports car") == 0, "VirtualDispatchThroughBase", "Calling through the base pointer dispatches to the leaf override.");

            RObject* AsObject = Sports;
            VerifyCheck(Sports->IsA<FTestVehicle>() && Sports->IsA<FTestCar>() && Sports->IsA<RObject>(), "IsAWalkedUpChain", "IsA<> is true for every ancestor.");
            VerifyCheck(Cast<FTestCar>(AsObject) == static_cast<FTestCar*>(Sports), "ClassCastFromBase", "Class cast from RObject* reaches the leaf's ancestor subobject.");
            VerifyCheck(Cast<FTestSportsCar>(AsObject) == Sports, "ClassCastExactLeaf", "Class cast to the exact leaf class succeeds.");

            FTestCar* Car = NewObject<FTestCar>();
            VerifyCheck(Cast<FTestSportsCar>(static_cast<RObject*>(Car)) == nullptr, "DowncastRejected", "Casting a real FTestCar to FTestSportsCar returns nullptr.");
            VerifyCheck(Cast<FTestVehicle>(Car) == static_cast<FTestVehicle*>(Car), "SiblingUpcast", "An instance of the middle class casts up to its base.");

            // The leaf's RIMPLEMENTS shadows the parent's list. The parent's interface must still be
            // found on the leaf by walking the class chain, and dispatch to the leaf override.
            ITestSensor* LeafSensor = Cast<ITestSensor>(Sports);
            ITestSolid* LeafSolid = Cast<ITestSolid>(Sports);
            VerifyCheck(LeafSensor != nullptr && LeafSensor->Reading() == 3, "InheritedInterfaceFromChain", "Interface declared by the base class resolves on the leaf and dispatches to the leaf override.");
            VerifyCheck(LeafSolid != nullptr && std::strcmp(LeafSolid->Solid(), "sports") == 0, "OwnInterfaceOnLeaf", "Interface declared by the leaf resolves on the leaf.");
            VerifyCheck(Cast<ITestSolid>(Car) == nullptr, "InterfaceNotOnSibling", "An interface added by the leaf is not visible on its parent.");
            VerifyCheck(
                LeafSensor == static_cast<ITestSensor*>(Sports),
                "InheritedInterfaceSameAddress",
                "The inherited interface resolves to the same subobject the compiler would compute."
            );

            Destroy(Car);
            Destroy(Sports);
            
        }
        //10. Interface test
        {
    constexpr const char* ModuleName = "Tests_InterfaceLifetimeTest";
    constexpr const char* ClassName = "FInterfaceLifetimeProbe";

    FModuleManager& Modules = FModuleManager::Get();

    // A runtime can partially prepare a module and then reject its load. The manager
    // must roll that notification back immediately, and a later unload must not repeat
    // a teardown callback that already succeeded.
    GTestModuleRuntime.FailNextLoadFor(FString(ModuleName));
    VerifyCheck(
        Modules.LoadModule(ModuleName) == nullptr,
        "InterfaceLifetimeRuntimeLoadRejected",
        "The fixture runtime can reject a module before its startup entry point runs."
    );
    VerifyCheck(
        GTestModuleRuntime.GetLoadAttempts() == 1 &&
        GTestModuleRuntime.GetTeardownAttempts() == 1,
        "InterfaceLifetimeFailedLoadRolledBack",
        "A failed runtime load notification is paired with one successful teardown notification."
    );
    VerifyCheck(
        Modules.UnloadModule(ModuleName),
        "InterfaceLifetimeFailedLoadRecordCleaned",
        "The failed load record can be removed without repeating completed runtime teardown."
    );
    VerifyCheck(
        GTestModuleRuntime.GetTeardownAttempts() == 1,
        "InterfaceLifetimeFailedLoadTeardownNotRepeated",
        "Cleanup of the failed load does not notify a runtime twice."
    );

    auto VerifyLoadedInterface = [&]()
    {
        const FClassInfo* Info = Registry.FindClass(ClassName);

        VerifyCheck(
            Info != nullptr,
            "InterfaceLifetimeClassRegistered",
            "The fixture class is registered."
        );

        const FImplementedInterface* Interface =
            Info ? Info->FindInterface(
                IInterfaceLifetimeProbe::StaticInterfaceName()
            ) : nullptr;

        VerifyCheck(
            Interface != nullptr && Interface->GetAddress != nullptr,
            "InterfaceLifetimeThunkRegistered",
            "The class metadata contains a valid interface thunk."
        );

        const RObject* CDO = Registry.GetCDO(ClassName);

        VerifyCheck(
            CDO != nullptr,
            "InterfaceLifetimeCDO",
            "The fixture class default object exists."
        );

        const IInterfaceLifetimeProbe* Probe =
            Cast<IInterfaceLifetimeProbe>(CDO);

        VerifyCheck(
            Probe != nullptr,
            "InterfaceLifetimeCast",
            "The CDO successfully casts to the interface."
        );

        VerifyCheck(
            Probe && Probe->GetProbeValue() == 0x1234,
            "InterfaceLifetimeDispatch",
            "The interface thunk reaches the correct virtual implementation."
        );
    };

    // First load.
    VerifyCheck(
        Modules.LoadModule(ModuleName) != nullptr,
        "InterfaceLifetimeFirstLoad",
        "The fixture module loads successfully."
    );

    VerifyLoadedInterface();

    auto VerifyInterfaceLifetimeFeature = [&](int32_t ExpectedCount)
    {
        const TArray<IInterfaceLifetimeFeature*> Features =
            Modules.GetModularFeatures<IInterfaceLifetimeFeature>();
        VerifyCheck(
            Features.Num() == ExpectedCount,
            "ModularFeatureRegistrationCount",
            "The feature registry exposes exactly the implementations owned by loaded providers."
        );
        if (ExpectedCount == 1)
        {
            VerifyCheck(
                Features[0]->GetFeatureValue() == 0x5A17,
                "ModularFeatureTypedDiscovery",
                "A consumer discovers and calls the provider through its abstract feature interface."
            );

            TSharedPtr<int32_t> CrossModuleShared = Features[0]->CreateSharedValue();
            VerifyCheck(
                CrossModuleShared && *CrossModuleShared == 0x5A17,
                "CrossModuleSharedAllocation",
                "The consumer can release a shared allocation created by the provider through Core's process-wide allocator."
            );
            CrossModuleShared.Reset();
        }
    };

    VerifyInterfaceLifetimeFeature(1);

    // The fixture module also compiled FunctionReflectionShared.h. Its copy of the class
    // must register as an agreeing duplicate, and the Tests-owned metadata must remain in
    // charge before and after the fixture module unloads.
    auto VerifySharedFunctionRegistration = [&]()
    {
        const FClassInfo* Shared = Registry.FindClass(FSharedFunctionObject::StaticClassName());

        VerifyCheck(
            Shared != nullptr && Shared->GetTypeInfo() != nullptr,
            "SharedFunctionClassRegistered",
            "The class declared in the shared header is registered."
        );

        VerifyCheck(
            Shared != nullptr && Shared->GetOwningModule() == "Tests_Tests",
            "SharedFunctionOwnerIsFirstModule",
            "The first module to load owns the shared class metadata."
        );

        const FTypeInfo* Type = Shared ? Shared->GetTypeInfo() : nullptr;
        VerifyCheck(
            Type != nullptr && Type->Functions.Num() == 4,
            "SharedFunctionCount",
            "Both modules agree on the shared class's function count."
        );

        VerifyCheck(
            Type != nullptr &&
            Type->Functions.Num() == 4 &&
            Type->Functions[0].Name == "Add" &&
            Type->Functions[1].Name == "Reset" &&
            Type->Functions[2].Name == "Touch" &&
            Type->Functions[3].Name == "GetValue",
            "SharedFunctionOrder",
            "Both modules agree on the shared class's function names and ordering."
        );

        VerifyCheck(
            Type != nullptr &&
            Type->Functions.Num() == 4 &&
            Type->Functions[0].Parameters.Num() == 2 &&
            Type->Functions[0].ReturnTypeName == QualifiedTypeName<int32_t>() &&
            Type->Functions[1].bReturnsVoid &&
            Type->Functions[3].bIsConst,
            "SharedFunctionSignatures",
            "Both modules agree on the shared class's function signatures."
        );
    };

    VerifySharedFunctionRegistration();

    // Force one runtime to refuse teardown. The first attempt must retain the
    // module; the second retries that callback and reaches contribution finalization.
    GTestModuleRuntime.FailNextTeardownFor(FString(ModuleName));
    VerifyCheck(
        !Modules.UnloadModule(ModuleName),
        "InterfaceLifetimeFirstUnloadDeferred",
        "A failed runtime teardown keeps the fixture module loaded for retry."
    );
    VerifyCheck(
        GTestModuleRuntime.GetTeardownAttempts() == 1,
        "InterfaceLifetimeTeardownFirstAttempt",
        "The test runtime received the first teardown attempt."
    );
    VerifyInterfaceLifetimeFeature(0);

    // Runtime teardown now succeeds, but the fixture deliberately leaves one
    // contribution registered for a later retry. Author FinalizeModule has already
    // succeeded and must not be called again.
    VerifyCheck(
        !Modules.UnloadModule(ModuleName),
        "InterfaceLifetimeFinalizationDeferred",
        "A blocked contribution keeps the fixture DLL loaded after author finalization."
    );
    VerifyCheck(
        GTestModuleRuntime.GetTeardownAttempts() == 2,
        "InterfaceLifetimeTeardownRetried",
        "The runtime whose teardown failed is retried, while its successful callback is remembered."
    );

    // The third attempt must skip the already-successful author finalizer and retry
    // only contribution unregistration. The fixture's author finalizer rejects a
    // second call, so success proves the wrapper retained its completion state.
    VerifyCheck(
        Modules.UnloadModule(ModuleName),
        "InterfaceLifetimeFinalizationNotRepeated",
        "The module unloads after contribution unregistration succeeds without rerunning author finalization."
    );
    VerifyCheck(
        GTestModuleRuntime.GetTeardownAttempts() == 2,
        "InterfaceLifetimeSuccessfulTeardownNotRepeated",
        "A runtime that already completed teardown is not called again on finalization retry."
    );

    VerifyCheck(
        !Modules.IsModuleLoaded(ModuleName),
        "InterfaceLifetimeUnloaded",
        "The module is no longer loaded."
    );
    VerifyInterfaceLifetimeFeature(0);

    VerifyCheck(
        Registry.FindClass(ClassName) == nullptr,
        "InterfaceLifetimeMetadataRemoved",
        "The fixture class metadata was removed during unload."
    );

    // The shared class belongs to the Tests module, so the fixture module's unload must not
    // remove it.
    VerifyCheck(
        Registry.FindClass(FSharedFunctionObject::StaticClassName()) != nullptr,
        "SharedFunctionSurvivesOtherModuleUnload",
        "A class owned by another loaded module survives an unrelated module's unload."
    );

    // Load the same DLL again. This creates a new registration and a new thunk.
    VerifyCheck(
        Modules.LoadModule(ModuleName) != nullptr,
        "InterfaceLifetimeSecondLoad",
        "The fixture module loads again successfully."
    );

    VerifyLoadedInterface();
    VerifySharedFunctionRegistration();
    VerifyInterfaceLifetimeFeature(1);

    // Keep handles created by the provider across attempted unloads. Strong ownership
    // pins the managed object; weak ownership pins the EASTL control block after expiry.
    const TArray<IInterfaceLifetimeFeature*> LifetimeFeatures =
        Modules.GetModularFeatures<IInterfaceLifetimeFeature>();
    TSharedPtr<int32_t> ProviderOwnedStrong =
        LifetimeFeatures.Num() == 1
            ? LifetimeFeatures[0]->CreateSharedValue()
            : TSharedPtr<int32_t>();
    TWeakPtr<int32_t> ProviderOwnedWeak(ProviderOwnedStrong);
    TSharedPtr<int32_t> ProviderOwnedCopy;
    ProviderOwnedCopy = ProviderOwnedStrong;
    TSharedPtr<int32_t> ProviderOwnedMoved;
    ProviderOwnedMoved = static_cast<TSharedPtr<int32_t>&&>(ProviderOwnedCopy);
    TWeakPtr<int32_t> ProviderOwnedWeakCopy;
    ProviderOwnedWeakCopy = ProviderOwnedWeak;
    TWeakPtr<int32_t> ProviderOwnedWeakMoved;
    ProviderOwnedWeakMoved = static_cast<TWeakPtr<int32_t>&&>(ProviderOwnedWeakCopy);
    TSharedPtr<int32_t> ProviderOwnedLocked = ProviderOwnedWeak.Lock();

    VerifyCheck(
        ProviderOwnedStrong && *ProviderOwnedStrong == 0x5A17 &&
        ProviderOwnedCopy && *ProviderOwnedCopy == 0x5A17 &&
        ProviderOwnedLocked && *ProviderOwnedLocked == 0x5A17,
        "ProviderSharedHandleCreated",
        "The provider creates a shared allocation that the consumer can retain and promote from weak ownership."
    );

    // A shared reference is a non-null contract over the same shared allocation.
    // Its wrapper must preserve the provider lease just like TSharedPtr does.
    {
        TSharedRef<int32_t> ProviderOwnedRef = ProviderOwnedStrong.ToSharedRef();
        TSharedRef<int32_t> CopiedRef = ProviderOwnedRef;
        TSharedRef<int32_t> MovedRef = std::move(CopiedRef);
        TSharedPtr<int32_t> RefAsShared = MovedRef;
        TWeakPtr<int32_t> RefAsWeak(MovedRef);
        TSharedPtr<int32_t> LockedFromRef = RefAsWeak.Lock();

        VerifyCheck(
            *ProviderOwnedRef == 0x5A17 &&
            *CopiedRef == 0x5A17 &&
            *MovedRef == 0x5A17 &&
            *RefAsShared == 0x5A17 &&
            LockedFromRef && *LockedFromRef == 0x5A17,
            "SharedReferenceConversions",
            "TSharedRef remains non-null across copy/move and converts to shared and weak handles."
        );
        VerifyCheck(
            !Modules.UnloadModule(ModuleName),
            "SharedReferenceBlocksUnload",
            "A TSharedRef retains the originating module lease."
        );
    }
    VerifyCheck(
        !Modules.UnloadModule(ModuleName),
        "StrongSharedHandleBlocksUnload",
        "A strong shared handle prevents its originating module from unloading."
    );

    ProviderOwnedStrong.Reset();
    VerifyCheck(
        ProviderOwnedLocked && *ProviderOwnedLocked == 0x5A17,
        "LockedHandleRetainsObject",
        "A promoted strong handle keeps the managed object alive after the original strong handle resets."
    );
    ProviderOwnedLocked.Reset();
    ProviderOwnedMoved.Reset();
    VerifyCheck(
        !ProviderOwnedWeak.Lock(),
        "WeakSharedHandleExpired",
        "The weak handle observes that the managed object has been destroyed."
    );
    VerifyCheck(
        !Modules.UnloadModule(ModuleName),
        "WeakSharedHandleBlocksUnload",
        "The weak handle keeps the module mapped while EASTL's control block remains alive."
    );
    ProviderOwnedWeak.Reset();
    VerifyCheck(
        !Modules.UnloadModule(ModuleName),
        "CopiedWeakHandleBlocksUnload",
        "A copied weak handle independently retains the module's control block code."
    );
    ProviderOwnedWeakMoved.Reset();

    VerifyCheck(
        !Modules.UnloadModule(ModuleName),
        "InterfaceLifetimeSecondUnloadDeferred",
        "The second module instance also waits for its contribution-unregistration retry."
    );
    VerifyCheck(
        GTestModuleRuntime.GetTeardownAttempts() == 3,
        "InterfaceLifetimeSecondTeardownAttempt",
        "The new module lifetime receives a fresh teardown callback."
    );
    VerifyCheck(
        Modules.UnloadModule(ModuleName),
        "InterfaceLifetimeSecondUnload",
        "The second module instance unloads after contribution unregistration is retried."
    );
    VerifyCheck(
        GTestModuleRuntime.GetTeardownAttempts() == 3,
        "InterfaceLifetimeSecondTeardownNotRepeated",
        "The successful teardown callback is not repeated during the second finalization retry."
    );

    VerifyCheck(
        Registry.FindClass(ClassName) == nullptr,
        "InterfaceLifetimeSecondCleanup",
        "The second unload also removes the class metadata."
    );
    VerifyInterfaceLifetimeFeature(0);
}

        // 11. Namespaced interfaces: same simple name, different types
        {
            VerifyCheck(
                std::strcmp(Gameplay::IInteractable::StaticInterfaceName(), "Gameplay::IInteractable") == 0 &&
                std::strcmp(Editor::IInteractable::StaticInterfaceName(), "Editor::IInteractable") == 0,
                "InterfaceNamesAreQualified",
                "Interfaces are named by the compiler's qualified name, not by the authored simple name."
            );

            FTestDualNamed* Dual = NewObject<FTestDualNamed>();
            VerifyCheck(Dual != nullptr, "DualNamedCreated", "Object implementing two same-named interfaces created.");

            Gameplay::IInteractable* GameplaySide = Cast<Gameplay::IInteractable>(Dual);
            Editor::IInteractable* EditorSide = Cast<Editor::IInteractable>(Dual);

            VerifyCheck(
                GameplaySide != nullptr && EditorSide != nullptr,
                "SameNamedInterfacesBothResolve",
                "Both interfaces resolve even though both are called IInteractable."
            );
            VerifyCheck(
                static_cast<void*>(GameplaySide) != static_cast<void*>(EditorSide),
                "SameNamedInterfacesDifferentSubobjects",
                "The two cast results are different subobjects, not one pointer reinterpreted."
            );
            VerifyCheck(
                std::strcmp(GameplaySide->Touch(), "gameplay") == 0 &&
                std::strcmp(EditorSide->Gizmo(), "editor") == 0,
                "SameNamedInterfacesDispatch",
                "Each cast dispatches to the implementation of the interface it was cast to."
            );

            const FClassInfo* Info = Registry.FindClass(FTestDualNamed::StaticClassName());
            const FImplementedInterface* GameplayEntry =
                Info ? Info->FindInterface(Gameplay::IInteractable::StaticInterfaceName()) : nullptr;
            const FImplementedInterface* EditorEntry =
                Info ? Info->FindInterface(Editor::IInteractable::StaticInterfaceName()) : nullptr;

            VerifyCheck(
                Info != nullptr &&
                Info->Interfaces.Num() == 2 &&
                GameplayEntry != nullptr &&
                EditorEntry != nullptr &&
                GameplayEntry != EditorEntry &&
                GameplayEntry->Name != EditorEntry->Name,
                "SameNamedInterfacesBothRegistered",
                "The class metadata holds two entries whose names differ only by namespace."
            );

            Destroy(Dual);
        }

        // 12. Unregistration order: a base class cannot leave while a subclass is registered
        {
            const FClassInfo* BaseBefore = Registry.FindClass(FTestUnloadBase::StaticClassName());
            const FClassInfo* DerivedBefore = Registry.FindClass(FTestUnloadDerived::StaticClassName());
            VerifyCheck(
                BaseBefore != nullptr && DerivedBefore != nullptr,
                "UnloadOrderClassesRegistered",
                "Both classes of the unregistration-order pair are registered."
            );

            VerifyCheck(
                !Registry.UnregisterClass<FTestUnloadBase>("Tests_Tests"),
                "BaseBlockedBySubclass",
                "The base class refuses to unregister while its subclass is still registered."
            );
            VerifyCheck(
                Registry.FindClass(FTestUnloadBase::StaticClassName()) == BaseBefore,
                "RefusedUnregisterChangesNothing",
                "A refused unregistration leaves the base class metadata in place."
            );

            VerifyCheck(
                Registry.UnregisterClass<FTestUnloadDerived>("Tests_Tests"),
                "SubclassUnregistered",
                "The subclass unregisters when nothing derives from it."
            );
            VerifyCheck(
                Registry.UnregisterClass<FTestUnloadBase>("Tests_Tests"),
                "BaseUnregisteredAfterSubclass",
                "The base class unregisters once the subclass is gone."
            );
            VerifyCheck(
                Registry.FindClass(FTestUnloadBase::StaticClassName()) == nullptr &&
                Registry.FindClass(FTestUnloadDerived::StaticClassName()) == nullptr,
                "UnloadOrderClassesGone",
                "Both classes are gone and the registry no longer knows them."
            );
        }

        // 13. Layout fingerprint: two modules that compiled one class differently are refused
        {
            const FClassInfo* Vehicle = Registry.FindClass(FTestVehicle::StaticClassName());
            VerifyCheck(
                Vehicle != nullptr && Vehicle->GetSize() != 0 && Vehicle->GetAlignment() != 0,
                "LayoutFingerprintRecorded",
                "The class reports the compiler's sizeof/alignof through its reflected type."
            );

            // Layout disagreement is rejected by the registry that owns layout. Two modules that
            // compiled one class differently never produce a second live descriptor.
            FReflectionRegistry& Reflection = FReflectionRegistry::Get();
            FTypeInfo WrongLayout = *Vehicle->GetTypeInfo();
            WrongLayout.Size += 8;
            VerifyCheck(
                Reflection.RegisterType(WrongLayout) == ETypeRegistrationResult::Failed,
                "LayoutMismatchRejected",
                "A descriptor with the same name and a different layout is rejected."
            );
            VerifyCheck(
                Registry.FindClass(FTestVehicle::StaticClassName()) == Vehicle &&
                Vehicle->GetSize() == sizeof(FTestVehicle),
                "LayoutMismatchKeepsOriginal",
                "The rejected descriptor did not replace the original metadata."
            );

            // A descriptor that is not the registry-owned one cannot become a class record:
            // FClassInfo stores a pointer, so a local copy would dangle.
            FTypeInfo LocalCopy = *Vehicle->GetTypeInfo();
            const EClassRegistrationResult Borrowed = Registry.RegisterClass(
                LocalCopy,
                "RObject",
                "Tests_LayoutMismatch",
                []() -> RObject* { return nullptr; },
                [](RObject*) {}
            );
            VerifyCheck(
                Borrowed == EClassRegistrationResult::Failed,
                "UnownedDescriptorRejected",
                "A class record cannot point at a descriptor the reflection registry does not own."
            );

            const EClassRegistrationResult Repeat = Registry.RegisterClass(
                *Vehicle->GetTypeInfo(),
                "RObject",
                "Tests_LayoutMismatch",
                []() -> RObject* { return nullptr; },
                [](RObject*) {}
            );

            VerifyCheck(
                Repeat == EClassRegistrationResult::AlreadyRegistered,
                "LayoutMatchAcceptedAsDuplicate",
                "The same class with the same layout is still accepted as an idempotent duplicate."
            );
        }
        
        // 14. Reflection: metadata, registration, inspection, visitation, code generation
        RunReflectionTests(&VerifyCheck);

        // 15. Function reflection: description, invocation, registration, RObject classes
        RunFunctionReflectionTests(&VerifyCheck);

        // 16. Startup infrastructure: INI reader, class identity, typed construction, object records
        RunStartupInfrastructureTests(&VerifyCheck);

        TELOS_LOG(LogCore, Info, "[Tests] All in-module assertions PASSED!");
        return true;
    }

    void ShutdownModule() override
    {
        // Confirm FailingModule's prefix class was cleaned up during deferred shutdown
        VerifyCheck(
            FObjectRegistry::Get().FindClass("FFailingModValidPrefix") == nullptr,
            "FailingModuleCleanupVerified",
            "FailingModule prefix class was unregistered cleanly during deferred shutdown."
        );
        TELOS_LOG(LogCore, Info, "[Tests] Test suite finished cleanly!");
    }
};

IMPLEMENT_MODULE(FTestsModule)