#pragma once
#include "RObjectAPI.h"
#include "ObjectRegistry.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Templates/TypeName.h"
#include "Templates/SmartPointer.h"
#include "Archive.h"
#include <cstddef>
#include <cstdint>
#include <type_traits>

class RObject;

class RObject_API RObject
{
public:
    using ThisClass = RObject;

    RObject(RObject* InOuter = nullptr);
    virtual ~RObject();

    RObject(const RObject&) = delete;
    RObject& operator=(const RObject&) = delete;
    RObject(RObject&&) = delete;
    RObject& operator=(RObject&&) = delete;

    void SetOuter(RObject* InOuter);
    RObject* GetOuter() const { return Outer; }
    const TArray<RObject*>& GetChildren() const { return OwnedChildren; }
    uint64_t GetUniqueID() const { return UniqueID; }

    // Default subobjects have a stable name within their immediate Outer. Ordinary objects
    // have an empty name. TemplateObject is the matching CDO object used to initialize this
    // allocation; it is non-owning and never substitutes for this object's runtime identity.
    const FString& GetDefaultSubobjectName() const { return DefaultSubobjectName; }
    bool IsDefaultSubobject() const { return !DefaultSubobjectName.IsEmpty(); }
    bool IsDefaultSubobjectSuppressed(const FString& Name) const
    {
        return !Name.IsEmpty() && SuppressedDefaultSubobjectNames.Contains(Name);
    }
    bool IsTemplateObject() const { return bIsTemplateObject; }
    const RObject* GetTemplateObject() const { return TemplateObject; }
    RObject* FindDefaultSubobject(const FString& Name) const;

    // Stable identity persisted by save data. Unlike UniqueID, this survives process restarts.
    const FString& GetPersistentID() const { return PersistentID; }

    static const char* StaticClassName() { return "RObject"; }
    virtual const char* GetClassName() const { return "RObject"; }

    // ==========================================================================
    // Complete-object pointer convention
    //
    // An RObject* may point at an RObject base subobject rather than at the start of the
    // complete object: a class may list another base before RObject. The object runtime
    // stores and compares these handles, but reflection accessors are compiled against the
    // complete type, so they must receive the complete-object address.
    //
    // Every RCLASS class overrides this accessor to return static_cast<void*>(this) in its
    // own type, which is the most-derived address. Callers that hand an object to
    // reflection (visitation, reflected property serialization) use this address, never a
    // raw static_cast<void*>(RObject*). References stored in reflected members follow the
    // same rule: the property accessor yields the canonical RObject handle, and the
    // referent's complete address is obtained here.
    // ==========================================================================
    virtual void* GetReflectionAddress() { return this; }
    const void* GetReflectionAddress() const
    {
        return const_cast<RObject*>(this)->GetReflectionAddress();
    }

    // O(1): the exact FClassInfo* is captured at construction, so this never hashes a name
    // and never calls a virtual function. Returns nullptr only for objects whose registration
    // was rejected (which is Fatal anyway).
    const FClassInfo* GetClass() const { return ClassInfo; }

    bool IsA(const FClassInfo* TargetClass) const
    {
        return ClassInfo && ClassInfo->IsChildOf(TargetClass);
    }

    // Cache the resolved class handle per queried type. Class metadata is stable between
    // registry mutations, and the epoch invalidates every cached handle before an unloaded
    // module can leave a dangling FClassInfo pointer behind.
    template <typename T>
    bool IsA() const
    {
        struct FClassCache
        {
            const FObjectRegistry* Registry = nullptr;
            uint64_t Epoch = 0;
            const FClassInfo* Class = nullptr;
        };
        static FClassCache Cache;

        const FObjectRegistry& Registry = FObjectRegistry::Get();
        const uint64_t CurrentEpoch = Registry.GetClassRegistryEpoch();
        if (Cache.Registry != &Registry || Cache.Epoch != CurrentEpoch)
        {
            Cache.Registry = &Registry;
            Cache.Class = Registry.FindClass(T::StaticClassName());
            Cache.Epoch = CurrentEpoch;
        }

        return IsA(Cache.Class);
    }

    // Finds the nearest object of type T in this object's Outer chain.
    // The current object is intentionally excluded, matching Unreal's GetTypedOuter().
    template <typename T>
    T* GetTypedOuter() const
    {
        static_assert(std::is_base_of_v<RObject, T>,
            "GetTypedOuter<T>() requires T to derive from RObject.");

        for (RObject* Current = Outer; Current; Current = Current->GetOuter())
        {
            if (Current->template IsA<T>())
            {
                return static_cast<T*>(Current);
            }
        }

        return nullptr;
    }

    void DestroyChildren();

    // Single process-wide counter, owned by Core.dll. Never a header static:
    // an 'inline static' member in a header is one counter PER DLL, which produces
    // colliding object IDs across modules.
    static uint64_t AllocateUniqueID();
    
    virtual void Serialize(FArchive& Ar);

    // Called by NewObject after the complete most-derived object has been constructed.
    // The base RObject constructor cannot dispatch lifecycle callbacks to the final type.
    virtual void PostConstruct() {}

protected:
    // Called before SetOuter mutates this object or an ancestor of this object.
    // Descendants can veto a transfer that would invalidate their ownership invariants.
    virtual bool CanChangeOuterHierarchy(
        RObject* ChangedAncestor,
        RObject* PreviousOuter,
        RObject* NewOuter) const
    {
        (void)ChangedAncestor;
        (void)PreviousOuter;
        (void)NewOuter;
        return true;
    }

    // Registry-driven lifecycle callbacks. BeginDestroy executes before the most-derived
    // destructor releases component-owned resources. Outer notifications run after reparenting.
    virtual void BeginDestroy() {}
    virtual void OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
    {
        (void)PreviousOuter;
        (void)NewOuter;
    }

    // Called on the moved object and its descendants after a live Outer-chain change.
    // Descendants keep their immediate Outer, but typed Outer lookups (World, owner, etc.)
    // may differ.
    virtual void OnOuterHierarchyChanged(
        RObject* ChangedAncestor,
        RObject* PreviousOuter,
        RObject* NewOuter)
    {
        (void)ChangedAncestor;
        (void)PreviousOuter;
        (void)NewOuter;
    }

    // Protected so that game code cannot construct an RObject anywhere but through the registry.
    // A class that needs a hand-written factory (or a test) exposes its own static MakeInstance(),
    // because a member of a derived class is allowed to call these.
    void* operator new(size_t Size) { return ::operator new(Size); }
    void operator delete(void* Ptr) { ::operator delete(Ptr); }

    friend class FObjectRegistry;
    template <typename TClass>
    friend struct TObjectRegistrar;

private:
    void AddChild(RObject* Child);
    void RemoveChild(RObject* Child);

    RObject* Outer = nullptr;
    TArray<RObject*> OwnedChildren;

    uint64_t UniqueID = 0;
    FString PersistentID;
    FString DefaultSubobjectName;
    TArray<FString> SuppressedDefaultSubobjectNames; // CDO-only constructor declarations
    RObject* TemplateObject = nullptr; // non-owning CDO/default-subobject counterpart
    bool bIsTemplateObject = false;
    FClassInfo* ClassInfo = nullptr;   // set by FObjectRegistry::RegisterInstance
};

// RObject and every complete derived type are engine-managed. Declare this specialization
// after RObject is complete so std::is_base_of is well-formed.
template <typename T>
struct TIsRObjectType<T, std::enable_if_t<std::is_base_of_v<RObject, std::remove_cv_t<T>>>> : std::true_type {};

namespace PropertyAccessorDetail
{
    template <typename T>
    struct TIsEngineObjectReference<T*, std::enable_if_t<std::is_base_of_v<RObject, std::remove_cv_t<T>>>>
        : std::true_type {};
}

namespace PropertyAccessorDetail
{
    // Engine references are stored as pointers to RObject or to a subclass. The canonical
    // handle is the RObject subobject, so the implicit upcast performs any
    // multiple-inheritance adjustment at compile time. The generic reflection layer only
    // sees the resulting void*.
    template <typename T>
    struct TEngineReferencePointer<T*, std::enable_if_t<std::is_base_of_v<RObject, std::remove_cv_t<T>>>>
    {
        static void* ToObject(T* Pointer)
        {
            return Pointer ? static_cast<void*>(static_cast<RObject*>(Pointer)) : nullptr;
        }
        static void FromObject(T*& Destination, void* Object)
        {
            Destination = Object ? static_cast<T*>(static_cast<RObject*>(Object)) : nullptr;
        }
        static FString GetPersistentID(T* Pointer)
        {
            return Pointer ? static_cast<RObject*>(Pointer)->GetPersistentID() : FString();
        }
    };
}

// Destroys an object and everything it owns. Refuses class default objects.
// Inline on purpose: delete needs access to RObject's protected operator delete, so the real
// implementation lives in FObjectRegistry. Being inline means there is no exported symbol and
// no dll-linkage declaration to keep in sync between the class and the free function.
inline bool Destroy(RObject* Obj)
{
    return FObjectRegistry::Get().DestroyObjectTree(Obj);
}

// ==============================================================================
// Safe Cross-DLL Cast<T>()
//
// Cast<To>() works for both kinds of target:
//
//   Cast<WFoo>(Object)    // class cast: walks the registered class chain
//   Cast<IMyFoo>(Object)  // interface cast: uses the generated interface thunk
//
// Both are null-safe and return nullptr when the object is not of that class / does not implement
// that interface. HeaderTool derives the interface list from public C++ base declarations, so
// reflected classes do not need a second RIMPLEMENTS() list.
// ==============================================================================

template <typename To, typename From>
To* Cast(From* Src)
{
    if (!Src)
    {
        return nullptr;
    }

    if constexpr (std::is_base_of_v<RObject, To>)
    {
        static_assert(std::is_base_of_v<RObject, From>,
            "Cast<RObjectSubclass>() requires an RObject source.");
        // Normalize through the RObject subobject. This supports base-typed sources and
        // multiple inheritance where RObject is not the first base.
        RObject* Object = static_cast<RObject*>(Src);
        return Object->template IsA<To>() ? static_cast<To*>(Object) : nullptr;
    }
    else
    {
        static_assert(std::is_base_of_v<To, From> || std::is_base_of_v<RObject, From>,
            "Cast<Interface>() from another interface supports upcasts only; keep the RObject* and cast from that.");

        if constexpr (std::is_base_of_v<RObject, From>)
        {
            const FClassInfo* ClassInfo = static_cast<const RObject*>(Src)->GetClass();
            if (!ClassInfo)
            {
                return nullptr;
            }
            return static_cast<To*>(ClassInfo->GetInterfaceAddress(
                const_cast<RObject*>(static_cast<const RObject*>(Src)),
                To::StaticInterfaceName()));
        }
        else
        {
            return static_cast<To*>(Src);
        }
    }
}

template <typename To, typename From>
const To* Cast(const From* Src)
{
    return Cast<To>(const_cast<From*>(Src));
}

// ==============================================================================
// Object creation.
//
// NewObject creates runtime objects and is rejected while a C++ constructor is executing.
// Constructor-declared structure uses CreateDefaultSubobject<T>(Name), whose name is
// stable within the owning object and whose instance is matched to the CDO template.
//
//   NewObject<T>()                         module package or active PostConstruct owner
//   NewObject<T>(Outer)                    explicit runtime owner
//   CreateDefaultSubobject<T>("Component") constructor-only default subobject
//
// Package hierarchy and module-code lifetime are tracked independently.
// ==============================================================================
// ModuleId is part of the specialization identity. Different baked modules must not
// COMDAT-merge NewObject<T>() and inherit another module's package identity.
template <typename T, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID>
T* NewObject()
{
    FObjectRegistry& Registry = FObjectRegistry::Get();

    RObject* Owner = Registry.GetConstructionSite();
    if (!Owner)
    {
        // The module's declared package is the default hierarchy root; module
        // lifetime is tracked independently by the object registry.
        Owner = Registry.GetModulePackage(FString(TELOS_CURRENT_MODULE_NAME));
    }
    if (!Owner)
    {
        TELOS_LOG(LogCore, Error, "[ObjectRegistry] No package is registered for module '{}'. Declare REGISTER_MODULE_PACKAGE in the module.", TELOS_CURRENT_MODULE_NAME);
        return nullptr;
    }

    const FClassInfo* RequiredClass = Registry.FindClass(T::StaticClassName());
    return static_cast<T*>(Registry.ConstructObjectOfType(T::StaticClassName(), Owner, RequiredClass));
}

template <typename T>
T* NewObject(RObject* Outer)
{
    FObjectRegistry& Registry = FObjectRegistry::Get();
    const FClassInfo* RequiredClass = Registry.FindClass(T::StaticClassName());
    return static_cast<T*>(Registry.ConstructObjectOfType(T::StaticClassName(), Outer, RequiredClass));
}

// Declares a constructor-owned default subobject. The runtime CDO supplies the matching
// template when constructing ordinary instances; Name is unique among this owner's direct
// default subobjects. It is intentionally unavailable outside a C++ constructor.
template <typename T>
T* CreateDefaultSubobject(const FString& Name)
{
    static_assert(std::is_base_of_v<RObject, T>,
        "CreateDefaultSubobject<T>() requires T to derive from RObject.");

    FObjectRegistry& Registry = FObjectRegistry::Get();
    const FClassInfo* RequiredClass = Registry.FindClass(T::StaticClassName());
    return static_cast<T*>(Registry.CreateDefaultSubobject(Name, RequiredClass));
}

template <typename T>
T* CreateDefaultSubobject(const char* Name)
{
    // Route null names through the registry's normal validation path so a CDO/template
    // construction is marked failed instead of silently omitting a declared subobject.
    return CreateDefaultSubobject<T>(FString(Name ? Name : ""));
}

// Suppresses a named subobject inherited from a base-class constructor. The decision is
// recorded in the CDO and replayed when ordinary instances are constructed.
inline bool DoNotCreateDefaultSubobject(const FString& Name)
{
    return FObjectRegistry::Get().DoNotCreateDefaultSubobject(Name);
}

inline bool DoNotCreateDefaultSubobject(const char* Name)
{
    return FObjectRegistry::Get().DoNotCreateDefaultSubobject(FString(Name ? Name : ""));
}

// Typed construction from a resolved class handle. The template argument supplies the
// compile-time base contract and the FClassInfo* supplies the concrete type, which is what a
// configuration file or a save record names. Returns null when Class is null, no longer
// registered, or not a descendant of T.
template <typename T>
T* NewObject(RObject* Outer, const FClassInfo* Class)
{
    static_assert(std::is_base_of_v<RObject, T>,
        "NewObject<T>(Outer, Class) requires T to derive from RObject.");

    FObjectRegistry& Registry = FObjectRegistry::Get();
    const FClassInfo* RequiredClass = Registry.FindClass(T::StaticClassName());
    return static_cast<T*>(Registry.ConstructObjectOfClass(Class, Outer, RequiredClass));
}

// LoadStaticClass() equivalent: resolves a configured identity (canonical reflected path or
// compiler-qualified C++ name) and verifies that it derives from T. No module is loaded; the
// class must already be registered, which for a configured engine class means its module must
// be in the boot set.
template <typename T>
const FClassInfo* LoadClass(const FString& PathOrName)
{
    return FObjectRegistry::Get().ResolveClass<T>(PathOrName);
}

// ==============================================================================
// TObjectRegistrar & RCLASS Macro
// ==============================================================================

template <typename TClass>
struct TObjectRegistrar
{
    explicit TObjectRegistrar(const FString& ModuleName)
    {
        FModuleClassRegistry::GetEntries(ModuleName).Add({
            [](const FString& OwningModule) -> bool
            {
                const EClassRegistrationResult Result =
                    FObjectRegistry::Get().RegisterClass<TClass>(OwningModule);
                return Result == EClassRegistrationResult::Registered ||
                    Result == EClassRegistrationResult::AlreadyRegistered;
            },
            [](const FString& OwningModule) -> bool
            {
                return FObjectRegistry::Get().UnregisterClass<TClass>(OwningModule);
            },
            [](const FString&) -> bool
            {
                return FObjectRegistry::Get().CompleteClassRegistration(TClass::StaticClassName());
            }
        });
    }
};

// RCLASS describes a class; it does not register it. The module header tool discovers
// declarations and emits module-local registration in Generated/ModuleReflection.cpp.
// Module identity therefore stays out of shared class definitions: including a class
// header from another module cannot register that class as owned by the consumer.
//
// REGISTER_OBJECT_CLASS remains available for translation-unit-local classes that cannot
// be included by generated source. New reflected classes should be declared in headers
// so the header tool can discover and register them automatically.
// Clang's AST header tool reads this marker. Other compilers see an ordinary
// constexpr member, so the annotation does not affect the runtime compiler ABI.
#if defined(__clang__)
    #define TELOS_REFLECTION_CLASS_ANNOTATION \
        __attribute__((annotate("Telos.Reflection.Class")))
#else
    #define TELOS_REFLECTION_CLASS_ANNOTATION
#endif

// HeaderTool reads RCLASS metadata from the active macro expansion. Keep this
// prefix marker compiler-neutral so it never changes declaration parsing or ABI.
#define RCLASS(...)

// Compatibility for translation-unit-local bootstrap/test classes. Reflected public
// declarations use the prefix RCLASS() plus the generated GENERATED() body.
#define RCLASS_LEGACY(ClassName) \
public: \
    using Super = ThisClass; \
    using ThisClass = ClassName; \
    static const char* StaticClassName() { return QualifiedTypeName<ClassName>(); } \
    const char* GetClassName() const override { return QualifiedTypeName<ClassName>(); } \
    void* GetReflectionAddress() override { return static_cast<void*>(this); } \
    static constexpr bool TELOS_REFLECTION_CLASS_ANNOTATION TelosReflectionClassMarker = true; \
    friend class FObjectRegistry; \
private:

#define TELOS_OBJECT_REGISTRAR_JOIN_IMPL(A, B) A##B
#define TELOS_OBJECT_REGISTRAR_JOIN(A, B) TELOS_OBJECT_REGISTRAR_JOIN_IMPL(A, B)

// Place once at namespace scope in the owning module's .cpp file.
#define REGISTER_OBJECT_CLASS(ClassName) \
    namespace { \
        static TObjectRegistrar<ClassName> \
            TELOS_OBJECT_REGISTRAR_JOIN(GObjectClassRegistrar_, __COUNTER__)( \
                FString(TELOS_CURRENT_MODULE_NAME)); \
    }

// Legacy compatibility for local classes that are not processed by HeaderTool. A
// HeaderTool-managed RCLASS derives its interface list directly from public C++ bases, so
// reflected classes should not declare a second interface list.

// Explicit registration for engine-intrinsic object classes. Unlike RCLASS
// contributions, these classes are registered by the object runtime bootstrap
// and do not depend on HeaderTool-generated module metadata.
#define REGISTER_INTRINSIC_OBJECT_CLASS(ClassName) \
    FObjectRegistry::Get().RegisterIntrinsicClass<ClassName>()

// Intrinsic RObject classes are declared by the object runtime rather than discovered
// by HeaderTool. Their package identity is explicit because intrinsic package roots
// have no outer from which that identity could be derived.
#define DECLARE_INTRINSIC_CLASS(ClassName, SuperClass, InPackagePath) \
public: \
    using Super = SuperClass; \
    using ThisClass = ClassName; \
    static const char* StaticClassName() { return #ClassName; } \
    static const char* StaticPackagePath() { return InPackagePath; } \
    const char* GetClassName() const override { return StaticClassName(); } \
    void* GetReflectionAddress() override { return static_cast<void*>(this); }

#define TELOS_REGISTER_MODULE_PACKAGE_IMPL(PackagePath, UniqueId) \
    namespace { \
        static bool TELOS_OBJECT_REGISTRAR_JOIN(TelosRegisterModulePackage_, UniqueId)(const FString& ModuleName) \
        { \
            return FObjectRegistry::Get().RegisterModulePackage(ModuleName, FString(PackagePath)); \
        } \
        static FModuleStartupRegistrar TELOS_OBJECT_REGISTRAR_JOIN(GModulePackageRegistrar_, UniqueId)( \
            FString(TELOS_CURRENT_MODULE_NAME), __FILE__, __LINE__, \
            &TELOS_OBJECT_REGISTRAR_JOIN(TelosRegisterModulePackage_, UniqueId)); \
    }

// Declare the module's default virtual package. CMake emits this contribution
// in a module-named generated translation unit, before HeaderTool-generated
// reflected class contributions are registered.
#define REGISTER_MODULE_PACKAGE(PackagePath) \
    TELOS_REGISTER_MODULE_PACKAGE_IMPL(PackagePath, __COUNTER__)
