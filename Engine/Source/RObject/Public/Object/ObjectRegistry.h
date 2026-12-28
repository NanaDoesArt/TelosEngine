#pragma once
#include "RObjectAPI.h"
#include "Logging/Log.h"
#include "Object/Interface.h"
#include "TypeInfo.h"
#include "TypeRegistration.h"
#include "Containers/String.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Array.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include "Templates/Function.h"

class RObject;
class RPackage;
struct FDefaultSubobjectInstancingContext;

// Result of a class registration.
//
// Registered and AlreadyRegistered are success. Explicit module-owned registration normally
// contributes a class once; AlreadyRegistered remains an idempotent result for repeated calls
// from the same owner. Deferred means its declared superclass has not registered yet; the
// module contribution registry retries it after other entries have had a chance to register.
// Failed is permanent.
enum class EClassRegistrationResult : uint8_t
{
    Registered,
    AlreadyRegistered,
    Deferred,
    Failed
};

// An RObject class is a reflected type that additionally carries object-runtime semantics.
//
// There is one description of the type, and FReflectionRegistry owns it. FClassInfo stores a
// pointer to that FTypeInfo and adds only the facts the object runtime owns: the base class,
// the factory, the default object, interfaces, instance accounting and the construction-site
// bookkeeping. Name, Path, OwningModule, Kind, Size, Alignment, Properties and Operations
// are read through TypeInfo; none of them is copied here.
//
// The dependency is one-directional: the object system knows reflection, reflection knows
// nothing about objects. TObjectRegistrar is the meeting point: it contributes the class to
// FReflectionRegistry first, then registers the runtime record that points at the result.
// Keeping the FTypeInfo pointer instead of a copy is what makes the two views incapable of
// drifting apart: there is only one view.
struct FClassInfo
{
    // Registry-owned, immutable while the class is registered, and never null for a class
    // that FObjectRegistry accepted. The type outlives the class record because module
    // teardown removes object classes before it unregisters the module's types.
    const FTypeInfo* TypeInfo = nullptr;

    FString SuperClassName;
    const FClassInfo* SuperClass = nullptr;

    // Complete-object address -> immediate reflected base subobject. The thunk is
    // instantiated in the class's owning module so multiple-inheritance adjustment
    // is performed by the compiler rather than guessed from layout.
    void* (*CastToSuper)(void*) = nullptr;

    RObject* ClassDefaultObject = nullptr;
    TFunction<RObject*()> Factory;
    TFunction<void(RObject*)> CdoDeleter;

    // Interfaces derived from the class's public base list by HeaderTool (or supplied
    // through the legacy RIMPLEMENTS compatibility path). Appended once before the CDO.
    TArray<FImplementedInterface> Interfaces;

    // Objects of this class created outside of a constructor (NewObject<T>() outside any
    // construction). These always block the class (and its module) from being unregistered.
    int32_t LiveInstanceCount = 0;

    // CDO templates and live instances of named default subobjects of this class. They keep this
    // class's module loaded while any foreign CDO or live owner still depends on their code.
    int32_t DefaultSubobjectCount = 0;

    void* GetSuperAddress(void* Address) const
    {
        return Address && CastToSuper ? CastToSuper(Address) : nullptr;
    }

    const FTypeInfo* GetTypeInfo() const { return TypeInfo; }
    const FString& GetName() const { return TypeInfo->Name; }
    const FString& GetPath() const { return TypeInfo->Path; }
    const FString& GetOwningModule() const { return TypeInfo->OwningModule; }
    std::size_t GetSize() const { return TypeInfo->Size; }
    std::size_t GetAlignment() const { return TypeInfo->Alignment; }
    ETypeKind GetKind() const { return TypeInfo->Kind; }
    const TArray<FPropertyInfo>& GetProperties() const { return TypeInfo->Properties; }
    const TArray<FFunctionInfo>& GetFunctions() const { return TypeInfo->Functions; }

    // Finds a property on this class or any ancestor. The type metadata holds only the
    // properties declared by that one class, so the super-class walk is what makes an
    // inherited reflected member visible on a subclass. The returned pointer is valid as
    // long as the owning class's type metadata is registered.
    const FPropertyInfo* FindProperty(const char* PropertyName) const
    {
        if (!PropertyName)
        {
            return nullptr;
        }

        for (const FClassInfo* Current = this; Current; Current = Current->SuperClass)
        {
            if (Current->TypeInfo)
            {
                if (const FPropertyInfo* Found = Current->TypeInfo->FindProperty(PropertyName))
                {
                    return Found;
                }
            }
        }
        return nullptr;
    }
    
    // Finds a function on this class or any ancestor. Inherited functions are discovered
    // through the same super-class walk as properties; they are never copied into every
    // subclass's metadata. The returned pointer stays valid while the owning class's type
    // metadata is registered.
    const FFunctionInfo* FindFunction(const char* FunctionName) const
    {
        if (!FunctionName)
        {
            return nullptr;
        }

        for (const FClassInfo* Current = this; Current; Current = Current->SuperClass)
        {
            if (Current->TypeInfo)
            {
                if (const FFunctionInfo* Found = Current->TypeInfo->FindFunction(FunctionName))
                {
                    return Found;
                }
            }
        }
        return nullptr;
    }


    bool IsChildOf(const FClassInfo* Other) const
    {
        if (!Other)
        {
            return false;
        }
        const FClassInfo* Current = this;
        while (Current)
        {
            if (Current == Other)
            {
                return true;
            }
            Current = Current->SuperClass;
        }
        return false;
    }

    // Looks in this class first, then in its super classes. The walk is what makes a
    // subclass inherit its parent's interfaces without re-listing them: the parent's
    // thunk casts RObject* to the parent, which is a plain upcast for a child instance.
    const FImplementedInterface* FindInterface(const char* InterfaceName) const
    {
        for (const FClassInfo* Current = this; Current; Current = Current->SuperClass)
        {
            for (const FImplementedInterface& Entry : Current->Interfaces)
            {
                if (Entry.Name == InterfaceName)
                {
                    return &Entry;
                }
            }
        }
        return nullptr;
    }

    // nullptr when the class (and its bases) does not implement the interface.
    void* GetInterfaceAddress(RObject* Object, const char* InterfaceName) const
    {
        const FImplementedInterface* Entry = FindInterface(InterfaceName);
        return (Entry && Entry->GetAddress) ? Entry->GetAddress(Object) : nullptr;
    }
};

// Appends one interface to a class's list, ignoring a duplicate name (interface diamonds).
//
// Defined in the Object module rather than inline so class metadata is mutated only inside the
// module that owns it and the attachment logic is not compiled into every module that includes
// this header. (IMPLEMENT_MODULE already routes every module's allocations through FMemory, so
// the FString is not crossing an allocator boundary either way.)
RObject_API void AddClassInterface(FClassInfo& Info, const char* InterfaceName, void* (*GetAddress)(RObject*));

namespace InterfaceRegistrationDetail
{
    // Object* -> TInterface*. Only the class's own translation unit can compute this offset.
    // The registry calls it for objects whose exact class is TClass or a subclass of it.
    template <typename TClass, typename TInterface>
    void* TInterfaceAddressThunk(RObject* Object)
    {
        return static_cast<TInterface*>(static_cast<TClass*>(Object));
    }

    template <typename TClass, typename TInterface>
    void TAddInterfaceOfType(FClassInfo& Info);

    // Expands an interface's InterfaceBases list. A non-template struct specialised on
    // TInterfaceList is the C++20 way to iterate a parameter pack without a helper lambda.
    template <typename TClass, typename TList>
    struct TInterfaceBasesAttacher;

    template <typename TClass, typename ...TInterfaces>
    struct TInterfaceBasesAttacher<TClass, TInterfaceList<TInterfaces...>>
    {
        static void Attach(FClassInfo& Info)
        {
            (TAddInterfaceOfType<TClass, TInterfaces>(Info), ...);
        }
    };

    template <typename TClass, typename TInterface>
    void TAddInterfaceOfType(FClassInfo& Info)
    {
        static_assert(
            std::is_base_of_v<TInterface, TClass>,
            "The generated interface list or RINTERFACE() names a type that this class does not inherit."
        );

        // Catches private and ambiguous inheritance with a readable error instead of a
        // pointer pointing at the wrong subobject.
        static_assert(
            std::is_convertible_v<TClass*, TInterface*>,
            "Interface base is private or ambiguous. Inherit it publicly and unambiguously, "
            "e.g. 'class WFoo : public RObject, public IFoo'."
        );

        AddClassInterface(Info, TInterface::StaticInterfaceName(), &TInterfaceAddressThunk<TClass, TInterface>);

        // Extending an interface is a promise to implement its bases too.
        if constexpr (requires { typename TInterface::InterfaceBases; })
        {
            TInterfaceBasesAttacher<TClass, typename TInterface::InterfaceBases>::Attach(Info);
        }
    }

    template <typename TClass>
    void TAttachClassInterfaces(FClassInfo& Info)
    {
        TInterfaceBasesAttacher<TClass, typename TClass::InterfaceTypes>::Attach(Info);
    }
}

class RObject_API FObjectRegistry
{
public:
    static FObjectRegistry& Get();

    void BindGameThread();
    bool IsOnGameThread() const;
    void CheckGameThread(const char* Operation) const;
    
    // ==========================================================================
    // Module package roots.
    //
    // Each module explicitly contributes its virtual package before class
    // contributions run. The package is the hierarchy root; module lifetime
    // accounting remains based on class ownership and live-instance records.
    // ==========================================================================
    // Registers the module's default virtual package. Its path is an explicit
    // namespace contribution and is never inferred from ModuleName.
    bool RegisterModulePackage(const FString& ModuleName, const FString& PackagePath);
    RObject* GetModulePackage(const FString& ModuleName) const;
    RPackage* FindPackageByPath(const FString& PackagePath) const;

    // Content packages are independent package roots created by runtime services
    // such as the Asset module. Unlike module packages, their lifetime is explicit
    // and is not tied to the module that contributed any contained asset classes.
    RPackage* CreateContentPackage(const FString& PackagePath);
    bool DestroyContentPackage(RPackage* Package);

    // Preflights every instance of the module's classes before mutation. If an instance is
    // owned outside the module's package, returns false and leaves the package untouched. Otherwise
    // destroys the package hierarchy and returns true. Foreign CDO subobjects are checked here as well.
    bool ReleaseModuleObjects(const FString& ModuleName);

    // Low-level runtime registration. TypeInfo must be the descriptor FReflectionRegistry
    // already owns for this class, and its Kind must be Class; the template below is the only
    // production caller and guarantees both. A class stores that pointer, never a copy.
    //
    // For a NEW runtime record, TypeInfo->OwningModule must equal ModuleName. Class and type
    // ownership are then the same fact: when the declaring module unloads, the runtime record
    // is removed first and the type it points at is removed second. A class registered by one
    // module against another module's type would outlive its own pointer.
    //
    // The module that explicitly contributes a class owns it. RCLASS itself does not register:
    // the owning module adds REGISTER_OBJECT_CLASS(TClass) in one of its .cpp files. A repeated
    // registration with the same base class is still accepted as an idempotent operation, while
    // a repeated name with a different base class is a real collision and is rejected.
    //
    // AttachInterfaces is called once, after the metadata exists and BEFORE the default object
    // is constructed, so a default object constructor can Cast<Interface>(this) like any other
    // object. It is null for classes that declare no interfaces.
    //
    // Returns Failed only for a rejected registration: an empty factory, a name collision, a
    // descriptor that is not the registry-owned Class type, or a type owned by a different
    // module. Layout disagreement is caught earlier, by FReflectionRegistry::RegisterType(),
    // which owns layout. Rethrows if the default object constructor throws, after rolling back.
    EClassRegistrationResult RegisterClass(
        const FTypeInfoHandle& TypeInfoHandle,
        const FString& SuperName,
        const FString& ModuleName,
        TFunction<RObject*()> Factory,
        TFunction<void(RObject*)> CdoDeleter,
        void (*AttachInterfaces)(FClassInfo&) = nullptr,
        void* (*CastToSuper)(void*) = nullptr
    );

    // Removes the class's metadata, but only if this module owns the class. A non-owner
    // contribution is a no-op, which keeps teardown safe if an idempotent duplicate was made.
    //
    // Returns false, leaving everything untouched, when the class cannot go away yet: another
    // registered class still names it as its base, ordinary instances exist, or default objects
    // of other modules still hold objects of this class. A false return is retryable: the caller
    // that is tearing a module down must keep the DLL loaded and try again once the blocking
    // module is gone.
    bool UnregisterClass(const FString& Name, const FString& ModuleName);

    // True when UnregisterModuleClasses(ModuleName) would remove every class the module owns
    // and return true. Never mutates anything. Checks the pins that ReleaseModuleObjects()
    // cannot clear: a subclass in another module, or a default subobject sitting inside another
    // module's default object. Ordinary instances are checked separately by ReleaseModuleObjects()
    // before that method destroys the module's package hierarchy.
    bool CanUnregisterModuleClasses(const FString& ModuleName) const;

    // Removes every class this module owns, retrying across base/subclass pairs the same way
    // FModuleClassRegistry::UnregisterAll() does. Called by the object runtime after
    // ReleaseModuleObjects() and before reflection unregisters the module's types: FClassInfo
    // points into FTypeInfo, so the runtime records have to disappear first. Returns false when
    // a class is pinned by another loaded module.
    bool UnregisterModuleClasses(const FString& ModuleName);

    // ModuleName is required on purpose: ownership decides which module may unregister the
    // class, and a default like "Unknown" would make that decision wrong.
    //
    // This is the RObject integration point. It contributes TClass to the generic reflection
    // registry as ETypeKind::Class through the same registration machinery ordinary structs use,
    // then registers the object-runtime record that points at the resulting FTypeInfo. The type
    // is removed again if the runtime registration fails, unless it already belonged to another
    // module's copy of the same header.
    template <typename TClass>
    EClassRegistrationResult RegisterIntrinsicClass()
    {
        const EClassRegistrationResult Result =
            RegisterClass<TClass>(FString(BootstrapModuleName));
        if ((Result == EClassRegistrationResult::Registered ||
             Result == EClassRegistrationResult::AlreadyRegistered) &&
            !CompleteClassRegistration(TClass::StaticClassName()))
        {
            return EClassRegistrationResult::Failed;
        }
        return Result;
    }

    template <typename TClass>
    EClassRegistrationResult RegisterClass(const FString& ModuleName)
    {
        // RCLASS derives StaticClassName() from the same token reflection uses as the type's
        // compiler-derived name. A hand-written registrar that reports a different name would
        // register a type under one key and an object class under another, or impersonate a
        // class that already exists. Reject it before either registry changes.
        if (std::strcmp(TClass::StaticClassName(), QualifiedTypeName<TClass>()) != 0)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ObjectRegistry] Refusing to register '{}': its StaticClassName() is '{}'. "
                "RCLASS derives both from the same token; a hand-written registrar must not rename the class.",
                QualifiedTypeName<TClass>(),
                TClass::StaticClassName()
            );
            return EClassRegistrationResult::Failed;
        }

        // Delegate the description to the existing generic path. No source token: the
        // declaration to re-emit is RCLASS, not RREFLECT_TYPE_WITH_KIND.
        const ETypeRegistrationResult TypeResult =
            RegisterReflectedTypeWithMetadata<TClass>(
                ModuleName,
                ETypeKind::Class,
                nullptr,
                TClassReflection<TClass>::GetMetadata(),
                // Generated member descriptors are held per module, then copied into the
                // existing reflected type registration path when this class is registered.
                TClassReflection<TClass>::GetProperties(),
                MakeValidatedFunctions<TClass>());

        if (TypeResult == ETypeRegistrationResult::Failed)
        {
            return EClassRegistrationResult::Failed;
        }

        const FTypeInfoHandle TypeInfoHandle = FReflectionRegistry::Get().FindTypeHandle<TClass>();
        if (!TypeInfoHandle)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ObjectRegistry] Registered the type of '{}' but could not find it back.",
                QualifiedTypeName<TClass>()
            );
            return EClassRegistrationResult::Failed;
        }

        FString SuperName = "";
        void* (*CastToSuper)(void*) = nullptr;
        if constexpr (!std::is_same_v<TClass, RObject>)
        {
            using TSuper = typename TClass::Super;
            SuperName = TSuper::StaticClassName();
            CastToSuper = [](void* Address) -> void*
            {
                return static_cast<TSuper*>(static_cast<TClass*>(Address));
            };
        }

        void (*AttachInterfaces)(FClassInfo&) = nullptr;
        if constexpr (requires { typename TClass::InterfaceTypes; })
        {
            AttachInterfaces = &InterfaceRegistrationDetail::TAttachClassInterfaces<TClass>;
        }

        EClassRegistrationResult Result = EClassRegistrationResult::Failed;
        try
        {
            Result = RegisterClass(
                TypeInfoHandle,
                SuperName,
                ModuleName,
                []() -> RObject* { return new TClass(); },
                [](RObject* Ptr) { delete static_cast<TClass*>(Ptr); },
                AttachInterfaces,
                CastToSuper
            );
        }
        catch (...)
        {
            if (TypeResult == ETypeRegistrationResult::Registered)
            {
                FReflectionRegistry::Get().UnregisterType<TClass>(ModuleName);
            }
            throw;
        }

        // A failed runtime registration must not leave type metadata this call created. A
        // duplicate type belongs to the first registering module and has to stay.
        if (Result == EClassRegistrationResult::Failed &&
            TypeResult == ETypeRegistrationResult::Registered)
        {
            FReflectionRegistry::Get().UnregisterType<TClass>(ModuleName);
        }

        return Result;
    }

    template <typename TClass>
    bool UnregisterClass(const FString& ModuleName)
    {
        return UnregisterClass(TClass::StaticClassName(), ModuleName);
    }

    // Completes a reflected class registration by constructing its CDO. Module class metadata
    // is registered in a first pass and completed in a second pass, so default-subobject
    // declarations may refer to any class declared in the same module.
    bool CompleteClassRegistration(const FString& Name);

    // Declares a named default subobject during a C++ constructor. This is the only
    // constructor-time object creation path.
    RObject* CreateDefaultSubobject(const FString& Name, const FClassInfo* RequiredBaseClass);
    bool DoNotCreateDefaultSubobject(const FString& Name);


    // Typed construction: rejects a null outer, nullptr RequiredBaseClass or incompatible classes
    // BEFORE constructing. Every object must be owned by something; NewObject<T>() supplies an
    // owner from context, and the registry refuses construction without one.
    RObject* ConstructObjectOfType(const FString& Name, RObject* InOuter, const FClassInfo* RequiredBaseClass);

    // Constructs a class that was already resolved (a config file, a save record, or a handle
    // obtained from FindClass()/ResolveClass()). ConstructObjectOfType() is the name-based
    // form of the same operation. The class pointer must currently belong to this registry;
    // RequiredBaseClass is the type-erased contract checked before the constructor runs.
    RObject* ConstructObjectOfClass(const FClassInfo* Class, RObject* InOuter, const FClassInfo* RequiredBaseClass);

    // Explicit unrestricted construction by class name (returns base RObject*). Also requires an outer.
    RObject* ConstructObjectByName(const FString& Name, RObject* InOuter);

    const RObject* GetCDO(const FString& Name) const;
    const FClassInfo* FindClass(const FString& Name) const;

    // Changes whenever class metadata is added or removed. Typed IsA caches use this
    // epoch to detect stale FClassInfo pointers across module unload/reload.
    uint64_t GetClassRegistryEpoch() const
    {
        CheckGameThread("GetClassRegistryEpoch");
        return ClassRegistryEpoch;
    }

    // Returns every registered subclass (including BaseClass), sorted by reflected name.
    // The returned pointers are non-owning and remain valid only while their modules stay loaded.
    TArray<const FClassInfo*> GetDerivedClasses(const FClassInfo* BaseClass) const;

    // Validates a non-owning class handle without dereferencing it. Handles become
    // stale when their owning module unregisters its reflected class.
    bool IsRegisteredClass(const FClassInfo* Class) const;
    const FClassInfo* FindClassByPath(const FString& Path) const;

    // Resolves a class identity: the canonical reflected path first
    // (<PackagePath>.<Namespace>.<Type>), then the compiler-qualified C++ name. This is the lookup a configuration file or a save
    // record goes through. It never loads a module: a class whose module is not loaded simply
    // does not resolve. Returns null for an empty or unknown identity.
    const FClassInfo* ResolveClass(const FString& PathOrName) const;

    // Resolves an identity and verifies that the result derives from T. Returns null when T
    // itself is not registered yet, the identity is unknown, or the class is unrelated to T.
    template <typename T>
    const FClassInfo* ResolveClass(const FString& PathOrName) const
    {
        const FClassInfo* Resolved = ResolveClass(PathOrName);
        const FClassInfo* Base = FindClass(T::StaticClassName());
        return (Resolved && Base && Resolved->IsChildOf(Base)) ? Resolved : nullptr;
    }

    // True while code of this module is still in use by something the module will not clean up by itself:
    //  - ordinary instances of the module's classes, and
    //  - default subobjects of the module's classes that sit inside default objects of OTHER modules.
    // Default subobjects owned by the module's own default objects do not count: they die when the module unloads.
    bool HasLiveInstancesForModule(const FString& ModuleName, int32_t* OutCount = nullptr) const;

    // Live instance tracking (stores exact FClassInfo* at construction so ~RObject never relies on virtual calls)
    void RegisterInstance(uint64_t UniqueID, RObject* Instance);
    void UnregisterInstance(uint64_t UniqueID);
    RObject* FindInstance(uint64_t UniqueID) const;
    bool IsRegisteredInstance(const RObject* Instance) const;
    bool IsObjectBeingDestroyed(const RObject* Instance) const;
    // Visits every registered instance, CDOs and default subobjects.
    // The visitor must not mutate the object registry or destroy instances during enumeration.
    void ForEachLiveObject(const TFunction<void(RObject*)>& Visitor) const;
    int32_t GetSharedReferenceCount(const RObject* Instance) const;
    // Resolves an object address without dereferencing it. Returns zero for null,
    // stale, or unregistered addresses; intended for raw-to-handle conversion.
    uint64_t FindUniqueID(const RObject* Instance) const;
    // Returns false when any object in the owned subtree is pinned. Used before
    // destructive operations so Outer trees are released as one lifetime unit.
    bool CanDestroyObjectTree(const RObject* Root, int32_t* OutPinnedCount = nullptr) const;
    // Resolves a strong handle. Destroy() refuses while any object in its Outer tree is pinned,
    // so a registered shared target is never in a deferred-destruction state.
    RObject* FindSharedInstance(uint64_t UniqueID) const;

    // Persistent IDs are serialized identities, not runtime handles. Restoring an ID is
    // permitted only for a registered live object and rejects collisions without mutation.
    RObject* FindObjectByPersistentID(const FString& PersistentID) const;
    bool RestorePersistentID(RObject* Instance, const FString& PersistentID);

    // Shared handles pin an object within its Outer tree. Destruction of any ancestor is
    // refused while a descendant is pinned; release handles and retry the tree operation.
    bool AddSharedReference(uint64_t UniqueID);
    void ReleaseSharedReference(uint64_t UniqueID);

    // Non-null while a constructor or PostConstruct callback is running. It supplies the
    // implicit Outer for NewObject() outside constructor execution; constructor-time creation
    // itself must use CreateDefaultSubobject().
    RObject* GetConstructionSite() const;

    // Dashboard/diagnostic count of ordinary live objects. Class default objects and their
    // owned default subobjects are excluded. Never use this to decide whether a module can
    // unload: that is HasLiveInstancesForModule().
    int32_t GetLiveObjectCount() const
    {
        CheckGameThread("GetLiveObjectCount");
        int32_t LiveCount = 0;
        for (const auto& Pair : Classes)
        {
            LiveCount += Pair.second.LiveInstanceCount;
        }
        return LiveCount;
    }

    int32_t GetRegisteredClassCount() const
    {
        CheckGameThread("GetRegisteredClassCount");
        return Classes.Num();
    }

    // Destroys an ordinary object tree. Returns false without mutation if any member is
    // pinned or the root is not destroyable. The registry is the only code allowed to delete.
    void DestroyObject(RObject* Obj);
    bool DestroyObjectTree(RObject* Obj);

    // Construction transaction used by graph loading. Every instance registered while
    // active is tracked independently of its Outer; commit keeps them, rollback destroys them.
    bool BeginObjectGraphLoad(TArray<uint64_t>& CreatedInstanceIDs);
    void CommitObjectGraphLoad(TArray<uint64_t>& CreatedInstanceIDs);
    bool RollbackObjectGraphLoad(TArray<uint64_t>& CreatedInstanceIDs);

    // Class default objects are owned by their FClassInfo and must never be destroyed by user code
    bool IsClassDefaultObject(uint64_t UniqueID) const;

    // Logs every ordinary object that is still alive and returns how many were found.
    // Call at shutdown to prove nothing was orphaned.
    int32_t AuditLiveObjects(const char* Phase) const;

    // Audits survivors, then destroys every class default object.
    //
    // Called by the object runtime when its own module is torn down, after every module that
    // can create objects has unloaded. Idempotent: a failed finalization can retry.
    void Shutdown();

private:

    template <typename TClass>
    static bool ValidateFunctionInstance(const void* Candidate)
    {
        return Get().IsRegisteredFunctionInstance<TClass>(Candidate);
    }

    template <typename TClass>
    static TArray<FFunctionInfo> MakeValidatedFunctions()
    {
        TArray<FFunctionInfo> Functions = TClassReflection<TClass>::GetFunctions();
        for (FFunctionInfo& Function : Functions)
            Function.ValidateInstance = &ValidateFunctionInstance<TClass>;
        return Functions;
    }

    template <typename TClass>
    bool IsRegisteredFunctionInstance(const void* Candidate) const
    {
        CheckGameThread("ValidateFunctionInstance");
        if (!Candidate)
            return false;

        // Resolve the candidate by address against the index built from live object
        // subobjects. Never cast or dereference the caller-supplied pointer.
        const uint64_t* UniqueID = FunctionInstances.Find(Candidate);
        if (!UniqueID)
            return false;

        const FLiveInstanceRecord* Record = LiveInstances.Find(*UniqueID);
        const FClassInfo* ExpectedClass = Classes.Find(TClass::StaticClassName());
        return Record && Record->Instance &&
            ExpectedClass && Record->ClassInfo && Record->ClassInfo->IsChildOf(ExpectedClass);
    }

    enum class EInstanceKind : uint8_t
    {
        Ordinary,           // runtime object created through NewObject; counted in LiveInstanceCount
        DefaultSubobject,   // named template or per-owner instance; counted in DefaultSubobjectCount
        ClassDefaultObject  // class template root, owned by FClassInfo, not counted
    };

    struct FLiveInstanceRecord
    {
        RObject* Instance = nullptr;
        FClassInfo* ClassInfo = nullptr;    // exact class of the object, always set
        FClassInfo* OwnerClass = nullptr;   // DefaultSubobject only: class whose CDO declares this hierarchy
        EInstanceKind Kind = EInstanceKind::Ordinary;
        int32_t SharedReferenceCount = 0;
        bool bIsTemplateObject = false;
        bool bIsBeingDestroyed = false;
        TArray<const void*> FunctionInstanceAddresses;
    };

    // Bookkeeping for one class default object construction (defined in Object.cpp)
    struct FCdoBuildContext;

    void ResolveSuperClasses();
    void RegisterFunctionInstanceAddresses(RObject* Instance);
    void AdvanceClassRegistryEpoch()
    {
        ++ClassRegistryEpoch;
        if (ClassRegistryEpoch == 0)
            ++ClassRegistryEpoch;
    }
    RObject* ConstructInternal(
        FClassInfo* Info,
        RObject* InOuter,
        const RObject* TemplateObject = nullptr,
        const FString& DefaultSubobjectName = FString(),
        FClassInfo* DefaultSubobjectOwnerClass = nullptr);
    void DestroyTemplateSubobject(RObject* Object);
    bool DestroyObjectTreeInternal(RObject* Object, bool bAllowAlreadyDestroying);
    void DestroyClassDefaultObject(FClassInfo& Info);
    int32_t DestroyUnownedDefaultSubobjects(FCdoBuildContext& Context, const RObject* Root);

    // Registers the engine's own bootstrap classes (RObject, RPackage) on first use.
    // Nobody registers these by hand. FObjectManager-independent: everything that needs a
    // FClassInfo goes through the registry first, so ordering is guaranteed.
    void EnsureBootstrapClasses();

    // Classes owned by this name can never match a real module, so bootstrap classes never
    // block a module from unloading and never appear in leak audits.
    static constexpr const char* BootstrapModuleName = "Telos.Bootstrap";

    // FClassInfo* is handed out and cached in several places: FClassInfo::SuperClass, the
    // FClassInfo* stored on every live object, and FLiveInstanceRecord::ClassInfo. Those pointers
    // point *into this map*, so the container must keep element addresses stable when another
    // class is inserted or erased. eastl::unordered_map is node-based and does exactly that.
    // Swapping in a flat container (vector-based hash map, sorted array) would silently dangle
    // every one of those pointers, so update the caches above in the same change if you ever do.
    TMap<FString, FClassInfo> Classes;
    // Address membership is separate from Classes so non-owning class handles can be
    // validated without scanning every registered class.
    TSet<const FClassInfo*> RegisteredClasses;
    uint64_t ClassRegistryEpoch = 1;
    TMap<uint64_t, FLiveInstanceRecord> LiveInstances;
    TMap<const RObject*, uint64_t> InstanceIDsByAddress;
    TMap<FString, RObject*> PersistentInstances;
    TMap<const void*, uint64_t> FunctionInstances;
    TMap<FString, RPackage*> ModulePackages;
    TMap<FString, RPackage*> ContentPackagesByPath;
    TMap<FString, RPackage*> PackagesByPath;
    FClassInfo* ActiveConstructingClass = nullptr;
    RObject* ActiveConstructionSite = nullptr;
    const RObject* ActiveConstructionTemplate = nullptr;
    FClassInfo* ActiveDefaultSubobjectOwnerClass = nullptr;
    FString ActiveDefaultSubobjectName;
    int32_t ActiveConstructorDepth = 0;
    FCdoBuildContext* ActiveCdoContext = nullptr;
    FDefaultSubobjectInstancingContext* ActiveInstancingContext = nullptr;
    bool bBootstrapClassesRegistered = false;
    bool bShutdownExecuted = false;
    TArray<uint64_t>* ActiveGraphLoadInstances = nullptr;

    friend class RObject;
};
