#include "Object/Object.h"
#include "Async/ThreadContext.h"
#include "Object/Package.h"
#include "Containers/Set.h"
#include "ReflectionRegistry.h"
#include "Serialization.h"
#include "Logging/Log.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <random>
#include <atomic>
#include <mutex>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    std::thread::id GGameThreadID = std::this_thread::get_id();

    // The ONE object id counter in the process. It lives here (inside the Object module) so
    // every module draws from the same sequence. A header-level 'inline static' would give
    // each DLL its own counter and produce colliding ids.
    std::atomic<uint64_t> GNextObjectID{ 1 };
    std::vector<const FClassInfo*> GActiveConstructorClasses;

    struct FScopedConstructorClass
    {
        explicit FScopedConstructorClass(const FClassInfo* Class)
        {
            GActiveConstructorClasses.push_back(Class);
        }
        ~FScopedConstructorClass()
        {
            GActiveConstructorClasses.pop_back();
        }
        FScopedConstructorClass(const FScopedConstructorClass&) = delete;
        FScopedConstructorClass& operator=(const FScopedConstructorClass&) = delete;
    };

    template <typename T>
class TScopedValue
    {
    public:
        TScopedValue(T& InValue, T NewValue)
            : Value(InValue), Previous(InValue)
        {
            Value = NewValue;
        }

        ~TScopedValue()
        {
            Value = Previous;
        }

        TScopedValue(const TScopedValue&) = delete;
        TScopedValue& operator=(const TScopedValue&) = delete;

    private:
        T& Value;
        T Previous;
    };

    // True if Ancestor appears anywhere in Obj's outer chain
    bool IsOwnedBy(const RObject* Obj, const RObject* Ancestor)
    {
        for (const RObject* Current = Obj ? Obj->GetOuter() : nullptr; Current; Current = Current->GetOuter())
        {
            if (Current == Ancestor)
            {
                return true;
            }
        }
        return false;
    }
}


uint64_t RObject::AllocateUniqueID()
{
    return GNextObjectID.fetch_add(1, std::memory_order_relaxed);
}

namespace
{
    FString GeneratePersistentObjectID(const TMap<FString, RObject*>& Existing)
    {
        // Generate a 128-bit random identifier. A collision is checked against the live
        // registry before publication; the ID is not derived from address, load order,
        // class, package, or runtime UniqueID.
        static std::random_device Random;
        char Buffer[33]{};
        for (;;)
        {
            const uint32_t A = Random();
            const uint32_t B = Random();
            const uint32_t C = Random();
            const uint32_t D = Random();
            std::snprintf(Buffer, sizeof(Buffer), "%08x%08x%08x%08x", A, B, C, D);
            FString Candidate(Buffer);
            if (!Existing.Find(Candidate))
                return Candidate;
        }
    }
}

void RObject::Serialize(FArchive& Ar)
{
    if (Ar.IsError())
        return;

    const FClassInfo* CurrentClass = GetClass();
    void* CurrentAddress = GetReflectionAddress();
    if (!CurrentClass || !CurrentAddress)
    {
        Ar.SetError();
        return;
    }

    // Each class owns only its declared property descriptors. Walk the inheritance
    // chain and adjust the complete-object address instead of assuming base subobjects
    // have a fixed offset (multiple inheritance is supported by FClassInfo's cast thunk).
    while (CurrentClass)
    {
        const FTypeInfo* TypeInfo = CurrentClass->GetTypeInfo();
        if (!TypeInfo)
        {
            Ar.SetError();
            return;
        }

        const FTypeInfoHandle Type =
            FReflectionRegistry::Get().FindTypeHandle(TypeInfo->Name);
        if (!Type || !SerializeReflectedProperties(Ar, CurrentAddress, Type))
        {
            Ar.SetError();
            return;
        }

        if (!CurrentClass->SuperClass)
            break;

        CurrentAddress = CurrentClass->GetSuperAddress(CurrentAddress);
        if (!CurrentAddress)
        {
            Ar.SetError();
            return;
        }
        CurrentClass = CurrentClass->SuperClass;
    }
}

// Everything the registry needs to know while one class default object is being constructed
struct FObjectRegistry::FCdoBuildContext
{
    FClassInfo* OwnerClass = nullptr;
    RObject* Root = nullptr;
    std::vector<uint64_t> CreatedIDs;
    bool bFailed = false;
};

struct FDefaultSubobjectInstancingContext
{
    struct FPair
    {
        const RObject* Template = nullptr;
        RObject* Instance = nullptr;
    };

    FClassInfo* OwnerClass = nullptr;
    std::vector<FPair> Pairs;
    std::unordered_map<const RObject*, RObject*> InstancesByTemplate;
    bool bFailed = false;
};

namespace
{
    bool IsCompositeReflectedType(const FTypeInfo* Type)
    {
        return Type && (Type->Kind == ETypeKind::Struct || Type->Kind == ETypeKind::Class);
    }

    bool RemapReference(
        void* Reference,
        bool bCanWrite,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        const TFunction<bool(void*)>& Assign)
    {
        RObject* Target = static_cast<RObject*>(Reference);
        if (!Target)
            return true;

        const auto Found = InstancesByTemplate.find(Target);
        if (Found != InstancesByTemplate.end())
            return bCanWrite && Assign && Assign(Found->second);

        // This construction context maps every template object owned by the class being
        // instantiated. An unmatched template is an external immutable class-default object
        // and remains a valid reference to that template.
        return true;
    }

    bool RemapReflectedValue(
        const FTypeInfo& Type,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth = 0);

    bool RemapPropertyValue(
        const FPropertyValueInfo& Info,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth = 0);

    struct FMapRemapContext
    {
        const FMapPropertyInfo* Map = nullptr;
        const FPropertyValueInfo* KeyInfo = nullptr;
        const FPropertyValueInfo* MappedValueInfo = nullptr;
        const std::unordered_map<const RObject*, RObject*>* InstancesByTemplate = nullptr;
        bool bCanWrite = false;
        bool bSuccess = true;
        uint32_t Depth = 0;
    };

    bool RemapArrayContents(
        const FArrayPropertyInfo& Array,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth);

    bool RemapMapContents(
        const FMapPropertyInfo& Map,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth);

    void RemapNestedMapEntry(const void* Key, const void* MapValue, void* RawContext)
    {
        auto& Context = *static_cast<FMapRemapContext*>(RawContext);
        if (!Context.bSuccess || !Context.InstancesByTemplate || !Context.Map)
            return;

        // TMap keys cannot be reassigned without rehashing the map. Traverse them read-only:
        // if a key contains a reference into the duplicated graph, RemapReference rejects
        // the operation rather than mutating a key in place and corrupting the hash table.
        if (Key)
        {
            if (Context.KeyInfo)
            {
                Context.bSuccess = RemapPropertyValue(
                    *Context.KeyInfo, const_cast<void*>(Key), *Context.InstancesByTemplate,
                    false, Context.Depth + 1);
            }
            else if (Context.Map->bKeysAreReferences && Context.Map->ResolveKeyReference)
            {
                RObject* Target = static_cast<RObject*>(Context.Map->ResolveKeyReference(Key));
                if (Target && (Context.InstancesByTemplate->find(Target) !=
                    Context.InstancesByTemplate->end() || Target->IsTemplateObject()))
                    Context.bSuccess = false;
            }
            else if (IsCompositeReflectedType(Context.Map->KeyType))
            {
                Context.bSuccess = RemapReflectedValue(
                    *Context.Map->KeyType, const_cast<void*>(Key),
                    *Context.InstancesByTemplate, false, Context.Depth + 1);
            }
        }

        if (!Context.bSuccess || !MapValue)
            return;

        if (Context.MappedValueInfo)
        {
            Context.bSuccess = RemapPropertyValue(
                *Context.MappedValueInfo, const_cast<void*>(MapValue), *Context.InstancesByTemplate,
                Context.bCanWrite, Context.Depth + 1);
        }
        else if (Context.Map->bValuesAreReferences && Context.Map->ResolveValueReference)
        {
            void* Reference = Context.Map->ResolveValueReference(MapValue);
            Context.bSuccess = RemapReference(
                Reference,
                Context.bCanWrite && Context.Map->AssignValueReference,
                *Context.InstancesByTemplate,
                [&](void* Replacement)
                {
                    return Context.Map->AssignValueReference &&
                        Context.Map->AssignValueReference(const_cast<void*>(MapValue), Replacement);
                });
        }
        else if (IsCompositeReflectedType(Context.Map->ValueType))
        {
            Context.bSuccess = RemapReflectedValue(
                *Context.Map->ValueType, const_cast<void*>(MapValue),
                *Context.InstancesByTemplate, Context.bCanWrite, Context.Depth + 1);
        }
    }

    bool RemapPropertyValue(
        const FPropertyValueInfo& Info,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth)
    {
        constexpr uint32_t MaxRemapDepth = 256;
        if (!Value)
            return true;
        if (Depth >= MaxRemapDepth)
            return false;

        switch (Info.Kind)
        {
        case EPropertyValueKind::EngineObjectReference:
        {
            if (!Info.ResolveReference)
                return false;
            void* Reference = Info.ResolveReference(Value);
            return RemapReference(
                Reference,
                bCanWrite && Info.AssignReference,
                InstancesByTemplate,
                [&](void* Replacement)
                {
                    return Info.AssignReference && Info.AssignReference(Value, Replacement);
                });
        }

        case EPropertyValueKind::Array:
            return RemapArrayContents(Info.Array, Value, InstancesByTemplate, bCanWrite, Depth + 1);

        case EPropertyValueKind::Map:
            return RemapMapContents(Info.Map, Value, InstancesByTemplate, bCanWrite, Depth + 1);

        case EPropertyValueKind::Value:
            return !IsCompositeReflectedType(Info.Type) ||
                RemapReflectedValue(*Info.Type, Value, InstancesByTemplate, bCanWrite, Depth + 1);

        default:
            return false;
        }
    }

    bool RemapArrayContents(
        const FArrayPropertyInfo& Array,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth)
    {
        constexpr uint32_t MaxRemapDepth = 256;
        if (!Value)
            return true;
        if (Depth >= MaxRemapDepth || !Array.Num || !Array.GetConst)
            return false;

        const int32_t Count = Array.Num(Value);
        const bool bArrayWritable = bCanWrite && Array.GetMutable != nullptr;
        for (int32_t Index = 0; Index < Count; ++Index)
        {
            const void* ConstElement = Array.GetConst(Value, Index);
            if (!ConstElement)
                continue;
            void* Element = bArrayWritable
                ? Array.GetMutable(Value, Index)
                : const_cast<void*>(ConstElement);
            if (!Element)
                return false;

            if (Array.ElementValueInfo)
            {
                if (!RemapPropertyValue(
                    *Array.ElementValueInfo, Element, InstancesByTemplate,
                    bArrayWritable, Depth + 1))
                    return false;
            }
            else if (Array.bElementsAreReferences && Array.ResolveReference)
            {
                void* Reference = Array.ResolveReference(Element);
                if (!RemapReference(
                    Reference, bArrayWritable && Array.AssignReference, InstancesByTemplate,
                    [&](void* Replacement)
                    {
                        return Array.AssignReference && Array.AssignReference(Element, Replacement);
                    }))
                    return false;
            }
            else if (IsCompositeReflectedType(Array.ElementType) &&
                !RemapReflectedValue(*Array.ElementType, Element, InstancesByTemplate,
                    bArrayWritable, Depth + 1))
            {
                return false;
            }
        }
        return true;
    }

    bool RemapMapContents(
        const FMapPropertyInfo& Map,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth)
    {
        constexpr uint32_t MaxRemapDepth = 256;
        if (!Value || Depth >= MaxRemapDepth || !Map.ForEach)
            return false;

        FMapRemapContext Context;
        Context.Map = &Map;
        Context.KeyInfo = Map.KeyValueInfo;
        Context.MappedValueInfo = Map.MappedValueInfo;
        Context.InstancesByTemplate = &InstancesByTemplate;
        Context.bCanWrite = bCanWrite;
        Context.Depth = Depth;
        Map.ForEach(Value, &RemapNestedMapEntry, &Context);
        return Context.bSuccess;
    }

    bool RemapReflectedValue(
        const FTypeInfo& Type,
        void* Value,
        const std::unordered_map<const RObject*, RObject*>& InstancesByTemplate,
        bool bCanWrite,
        uint32_t Depth)
    {
        constexpr uint32_t MaxRemapDepth = 256;
        if (!Value)
            return true;
        if (Depth >= MaxRemapDepth)
            return false;

        for (const FPropertyInfo& Property : Type.Properties)
        {
            if (Property.Reference == EPropertyReference::EngineObject)
            {
                if (!Property.ResolveReference)
                    return false;
                void* Reference = Property.ResolveReference(Value);
                if (!RemapReference(
                    Reference,
                    bCanWrite && Property.GetMutable && Property.AssignReference,
                    InstancesByTemplate,
                    [&](void* Replacement)
                    {
                        return Property.AssignReference &&
                            Property.AssignReference(Value, Replacement);
                    }))
                    return false;
                continue;
            }

            if (Property.Array.IsArray())
            {
                const void* ConstAddress = Property.GetConst ? Property.GetConst(Value) : nullptr;
                if (!ConstAddress)
                    continue;
                void* Address = bCanWrite && Property.GetMutable
                    ? Property.GetMutable(Value)
                    : const_cast<void*>(ConstAddress);
                if (!Address || !RemapArrayContents(
                    Property.Array, Address, InstancesByTemplate,
                    bCanWrite && Property.GetMutable, Depth + 1))
                    return false;
                continue;
            }

            if (Property.Map.IsMap())
            {
                const void* ConstAddress = Property.GetConst ? Property.GetConst(Value) : nullptr;
                if (!ConstAddress)
                    continue;
                void* Address = bCanWrite && Property.GetMutable
                    ? Property.GetMutable(Value)
                    : const_cast<void*>(ConstAddress);

                if (!Address || !RemapMapContents(
                    Property.Map, Address, InstancesByTemplate,
                    bCanWrite && Property.GetMutable, Depth + 1))
                    return false;
                continue;
            }

            if (IsCompositeReflectedType(Property.Type) && Property.GetConst)
            {
                const void* ConstMember = Property.GetConst(Value);
                if (!ConstMember)
                    continue;
                void* Member = bCanWrite && Property.GetMutable
                    ? Property.GetMutable(Value)
                    : const_cast<void*>(ConstMember);
                if (!RemapReflectedValue(
                    *Property.Type, Member, InstancesByTemplate,
                    bCanWrite && Property.GetMutable, Depth + 1))
                    return false;
            }
        }
        return true;
    }

    bool ValidateDefaultSubobjectTree(const RObject* Template, const RObject* Instance)
    {
        if (!Template || !Instance)
            return false;

        for (RObject* TemplateChild : Template->GetChildren())
        {
            if (!TemplateChild || !TemplateChild->IsDefaultSubobject())
                return false;
            RObject* InstanceChild =
                Instance->FindDefaultSubobject(TemplateChild->GetDefaultSubobjectName());
            if (!InstanceChild || InstanceChild->GetClass() != TemplateChild->GetClass())
                return false;
            if (!ValidateDefaultSubobjectTree(TemplateChild, InstanceChild))
                return false;
        }

        for (RObject* InstanceChild : Instance->GetChildren())
        {
            if (!InstanceChild || !InstanceChild->IsDefaultSubobject())
                return false;
            if (!Template->FindDefaultSubobject(InstanceChild->GetDefaultSubobjectName()))
                return false;
        }
        return true;
    }

    bool CopyClassDefaults(const RObject* Template, RObject* Instance)
    {
        if (!Template || !Instance || Template->GetClass() != Instance->GetClass())
            return false;

        const FClassInfo* CurrentClass = Template->GetClass();
        const void* TemplateAddress = Template->GetReflectionAddress();
        void* InstanceAddress = Instance->GetReflectionAddress();

        while (CurrentClass && TemplateAddress && InstanceAddress)
        {
            for (const FPropertyInfo& Property : CurrentClass->GetProperties())
            {
                if (!Property.GetMutable)
                    continue;
                if (!Property.CopyValue || !Property.CopyValue(InstanceAddress, TemplateAddress))
                {
                    TELOS_LOG(LogCore, Error,
                        "[ObjectRegistry] Cannot instantiate default property '{}.{}': the reflected member is not copy-assignable.",
                        CurrentClass->GetPath().CStr(), Property.Name.CStr());
                    return false;
                }
            }

            if (!CurrentClass->SuperClass)
                break;
            TemplateAddress = CurrentClass->GetSuperAddress(const_cast<void*>(TemplateAddress));
            InstanceAddress = CurrentClass->GetSuperAddress(InstanceAddress);
            CurrentClass = CurrentClass->SuperClass;
        }
        return true;
    }

    bool ApplyTemplateDefaults(FDefaultSubobjectInstancingContext& Context)
    {
        if (Context.bFailed || Context.Pairs.empty())
            return false;

        for (const auto& Pair : Context.Pairs)
            if (!CopyClassDefaults(Pair.Template, Pair.Instance))
                return false;

        for (const auto& Pair : Context.Pairs)
        {
            const FClassInfo* CurrentClass = Pair.Template->GetClass();
            const void* TemplateAddress = Pair.Template->GetReflectionAddress();
            void* InstanceAddress = Pair.Instance->GetReflectionAddress();
            while (CurrentClass && TemplateAddress && InstanceAddress)
            {
                if (!RemapReflectedValue(
                    *CurrentClass->GetTypeInfo(), InstanceAddress,
                    Context.InstancesByTemplate, true))
                    return false;

                if (!CurrentClass->SuperClass)
                    break;
                TemplateAddress = CurrentClass->GetSuperAddress(const_cast<void*>(TemplateAddress));
                InstanceAddress = CurrentClass->GetSuperAddress(InstanceAddress);
                CurrentClass = CurrentClass->SuperClass;
            }
        }
        return true;
    }

    void CollectDefaultSubobjectReplacements(
        const RObject* Previous,
        RObject* Replacement,
        std::unordered_map<const RObject*, RObject*>& Replacements)
    {
        if (!Previous)
            return;

        Replacements.emplace(Previous, Replacement);
        for (RObject* PreviousChild : Previous->GetChildren())
        {
            if (!PreviousChild)
                continue;
            RObject* ReplacementChild = Replacement
                ? Replacement->FindDefaultSubobject(PreviousChild->GetDefaultSubobjectName())
                : nullptr;

            // A matching name is not sufficient for replacement: reflected properties
            // may hold a typed pointer to the previous child. Only map to a class that
            // preserves that pointer's inheritance contract. An incompatible reintroduced
            // child is a different object, so references to the previous child are cleared.
            if (ReplacementChild &&
                (!PreviousChild->GetClass() || !ReplacementChild->GetClass() ||
                 !ReplacementChild->GetClass()->IsChildOf(PreviousChild->GetClass())))
            {
                ReplacementChild = nullptr;
            }

            CollectDefaultSubobjectReplacements(PreviousChild, ReplacementChild, Replacements);
        }
    }

    bool RemapDefaultSubobjectReferences(
        RObject* Owner,
        const std::unordered_map<const RObject*, RObject*>& Replacements)
    {
        if (!Owner)
            return false;

        std::vector<RObject*> Pending{ Owner };
        while (!Pending.empty())
        {
            RObject* Object = Pending.back();
            Pending.pop_back();
            if (!Object || !Object->GetClass())
                return false;

            const FClassInfo* CurrentClass = Object->GetClass();
            void* Address = Object->GetReflectionAddress();
            while (CurrentClass && Address)
            {
                if (!RemapReflectedValue(*CurrentClass->GetTypeInfo(), Address, Replacements, true))
                    return false;
                if (!CurrentClass->SuperClass)
                    break;
                Address = CurrentClass->GetSuperAddress(Address);
                CurrentClass = CurrentClass->SuperClass;
            }

            for (RObject* Child : Object->GetChildren())
                if (Child)
                    Pending.push_back(Child);
        }
        return true;
    }
}


FObjectRegistry& FObjectRegistry::Get()
{
    // The object registry is a process-lifetime service. Shared object handles may
    // be static/global and release during C++ static destruction, which can happen
    // after ordinary function-local statics have already been destroyed. Keep the
    // registry alive until process termination so late handle releases cannot call
    // into a destroyed singleton.
    static FObjectRegistry* Instance = new FObjectRegistry();
    return *Instance;
}

void FObjectRegistry::BindGameThread()
{
    GGameThreadID = std::this_thread::get_id();
    FThreadContext::BindCurrentThread(EThreadRole::Game);
}

bool FObjectRegistry::IsOnGameThread() const
{
    return std::this_thread::get_id() == GGameThreadID;
}

void FObjectRegistry::CheckGameThread(const char* Operation) const
{
    if (!IsOnGameThread())
    {
        TELOS_LOG(LogCore, Fatal, "[ObjectRegistry] Thread violation: '{}' called off the Game Thread!", Operation);
    }
}

void AddClassInterface(
    FClassInfo& Info,
    const char* InterfaceName,
    void* (*GetAddress)(RObject*)
)
{
    if (!InterfaceName || !*InterfaceName || !GetAddress)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Ignoring an invalid interface registration on '{}'.",
            Info.GetName().CStr()
        );
        return;
    }

    // Avoid duplicate entries, including interface diamonds.
    for (const FImplementedInterface& Existing : Info.Interfaces)
    {
        if (Existing.Name == InterfaceName)
        {
            return;
        }
    }

    FImplementedInterface Entry;
    Entry.Name = FString(InterfaceName);
    Entry.GetAddress = GetAddress;

    Info.Interfaces.Add(std::move(Entry));
}

EClassRegistrationResult FObjectRegistry::RegisterClass(
    const FTypeInfoHandle& TypeInfoHandle,
    const FString& SuperName,
    const FString& ModuleName,
    TFunction<RObject*()> Factory,
    TFunction<void(RObject*)> CdoDeleter,
    void (*AttachInterfaces)(FClassInfo&),
    void* (*CastToSuper)(void*))
{
    CheckGameThread("RegisterClass");

    if (!TypeInfoHandle)
        return EClassRegistrationResult::Failed;
    const FTypeInfo& TypeInfo = *TypeInfoHandle;

    // Bootstrap classes must exist before any other class. Otherwise a module could register a
    // class that claims the name "RObject" first, and the real one would later be ignored as a
    // duplicate. Idempotent: the flag is set before the bootstrap registrations run.
    EnsureBootstrapClasses();

    if (!Factory)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Cannot register '{}': factory is empty.",
            TypeInfo.Name.CStr()
        );
        return EClassRegistrationResult::Failed;
    }

    // FClassInfo stores a pointer, so the descriptor the caller handed us must be the one the
    // reflection registry owns and keeps alive. A local FTypeInfo (or a copy) would dangle the
    // moment this call returns, taking every GetName()/GetSize()/property lookup with it.
    FReflectionRegistry& Reflection = FReflectionRegistry::Get();
    const FTypeInfoHandle RegisteredTypeHandle = Reflection.FindTypeHandle(TypeInfo.Name);
    const FTypeInfo* RegisteredType = RegisteredTypeHandle.Get();
    if (RegisteredType != &TypeInfo || TypeInfo.Kind != ETypeKind::Class)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Cannot register '{}': the descriptor is not the registered Class type owned by FReflectionRegistry.",
            TypeInfo.Name.CStr()
        );
        return EClassRegistrationResult::Failed;
    }

    // A class declared in a header is compiled into every module that includes it, so the same
    // class legitimately arrives more than once. The first registrant owns it, and the first
    // registrant is always the declaring module: including a header requires depending on the
    // module that owns it, and dependencies boot first.
    if (const FClassInfo* Existing = Classes.Find(TypeInfo.Name))
    {
        if (Existing->SuperClassName == SuperName)
        {
            TELOS_LOG(
                LogCore,
                Verbose,
                "[ObjectRegistry] '{}' already registered by '{}'; ignoring duplicate registration from '{}'.",
                TypeInfo.Name.CStr(),
                Existing->GetOwningModule().CStr(),
                ModuleName.CStr()
            );

            return EClassRegistrationResult::AlreadyRegistered;
        }

        // Same name, different base class: two different classes fighting over one name.
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Class name collision for '{}': module '{}' registered it with base '{}', module '{}' tried to register it with base '{}'.",
            TypeInfo.Name.CStr(),
            Existing->GetOwningModule().CStr(),
            Existing->SuperClassName.IsEmpty() ? "None" : Existing->SuperClassName.CStr(),
            ModuleName.CStr(),
            SuperName.IsEmpty() ? "None" : SuperName.CStr()
        );
        return EClassRegistrationResult::Failed;
    }

    // The declaring module owns both facts. A new runtime record may not point at a type that
    // belongs to a different module: unloading that module would erase the type while this class
    // still names it.
    if (TypeInfo.OwningModule != ModuleName)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Cannot register '{}' for module '{}': its type is owned by '{}'. "
            "A class and its type must have the same owner.",
            TypeInfo.Name.CStr(),
            ModuleName.CStr(),
            TypeInfo.OwningModule.CStr()
        );
        return EClassRegistrationResult::Failed;
    }

    // A class must never enter the registry with an unresolved superclass. Resolve this
    // before inserting metadata or constructing a CDO, so failure leaves both registries
    // unchanged and cannot expose a temporarily broken inheritance graph.
    if (!SuperName.IsEmpty() && !Classes.Find(SuperName))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Refusing to register '{}' (module '{}'): base class '{}' is not registered. "
            "The base module must boot first; check the module dependency.",
            TypeInfo.Name.CStr(),
            ModuleName.CStr(),
            SuperName.CStr()
        );
        return EClassRegistrationResult::Deferred;
    }

    FClassInfo NewClass;
    NewClass.TypeInfo = &TypeInfo;
    NewClass.SuperClassName = SuperName;
    NewClass.CastToSuper = CastToSuper;
    NewClass.Factory = std::move(Factory);
    NewClass.CdoDeleter = std::move(CdoDeleter);

    Classes.Add(TypeInfo.Name, eastl::move(NewClass));
    ResolveSuperClasses();

    FClassInfo* ClassInfo = Classes.Find(TypeInfo.Name);
    if (!ClassInfo)
        return EClassRegistrationResult::Failed;

    RegisteredClasses.Add(ClassInfo);
    AdvanceClassRegistryEpoch();

    if (AttachInterfaces)
        AttachInterfaces(*ClassInfo);

    TELOS_LOG(
        LogCore,
        Verbose,
        "[ObjectRegistry] Registered class metadata: {} (Super: {}, Module: {})",
        TypeInfo.Name.CStr(),
        SuperName.IsEmpty() ? "None" : SuperName.CStr(),
        ModuleName.CStr()
    );
    return EClassRegistrationResult::Registered;
}

bool FObjectRegistry::CompleteClassRegistration(const FString& Name)
{
    CheckGameThread("CompleteClassRegistration");
    FClassInfo* ClassInfo = Classes.Find(Name);
    if (!ClassInfo)
        return false;
    if (ClassInfo->ClassDefaultObject)
        return true;
    if (!ClassInfo->Factory)
        return false;

    if (std::find(GActiveConstructorClasses.begin(), GActiveConstructorClasses.end(), ClassInfo) !=
        GActiveConstructorClasses.end())
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Recursive constructor cycle detected while building CDO '{}'.",
            ClassInfo->GetPath().CStr());
        return false;
    }

    FCdoBuildContext Context;
    Context.OwnerClass = ClassInfo;
    try
    {
        TScopedValue<FCdoBuildContext*> CdoScope(ActiveCdoContext, &Context);
        TScopedValue<FClassInfo*> ClassScope(ActiveConstructingClass, ClassInfo);
        TScopedValue<RObject*> SiteScope(ActiveConstructionSite, nullptr);
        TScopedValue<const RObject*> TemplateScope(ActiveConstructionTemplate, nullptr);
        TScopedValue<FClassInfo*> OwnerScope(ActiveDefaultSubobjectOwnerClass, nullptr);
        TScopedValue<FString> NameScope(ActiveDefaultSubobjectName, FString());
        TScopedValue<int32_t> ConstructorScope(ActiveConstructorDepth, ActiveConstructorDepth + 1);
        FScopedConstructorClass ConstructorClassScope(ClassInfo);
        ClassInfo->ClassDefaultObject = ClassInfo->Factory();
    }
    catch (...)
    {
        DestroyUnownedDefaultSubobjects(Context, nullptr);
        throw;
    }

    if (!ClassInfo->ClassDefaultObject || Context.bFailed ||
        DestroyUnownedDefaultSubobjects(Context, ClassInfo->ClassDefaultObject) > 0)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Failed to build the class default object for '{}'.",
            ClassInfo->GetPath().CStr());
        DestroyClassDefaultObject(*ClassInfo);
        return false;
    }

    RegisterFunctionInstanceAddresses(ClassInfo->ClassDefaultObject);
    return true;
}

bool FObjectRegistry::UnregisterClass(const FString& Name, const FString& ModuleName)
{
    CheckGameThread("UnregisterClass");

    FClassInfo* ClassInfo = Classes.Find(Name);
    if (!ClassInfo)
    {
        // Already removed. A finalization that is retried must report success.
        return true;
    }

    // Header-defined classes are registered by the declaring module. Every other module has its
    // own ignored copy of the registrar, and must not remove metadata that is not theirs: that
    // would delete the class out from under the module that still uses it.
    if (ClassInfo->GetOwningModule() != ModuleName)
    {
        return true;
    }

    // A registered subclass stores this FClassInfo* in its SuperClass field, and
    // ResolveSuperClasses() would null it once the name is gone. A subclass in another module
    // would then stay registered with a broken class graph: IsA<>, Cast<> to any ancestor and the
    // interface chain walk would all stop seeing this class while its code is still loaded.
    //
    // Refuse instead, and let the caller retry once the dependent module is gone. Same-module
    // subclasses are the normal case: registration order inside one module is not guaranteed, so
    // the module's unregistration pass retries this class after its subclasses are removed.
    for (const auto& Pair : Classes)
    {
        const FClassInfo& Other = Pair.second;
        if (Other.SuperClass == ClassInfo)
        {
            TELOS_LOG(
                LogCore,
                Warning,
                "[ObjectRegistry] Delaying unregistration of '{}': subclass '{}' (module '{}') is still registered.",
                Name.CStr(),
                Other.GetName().CStr(),
                Other.GetOwningModule().CStr()
            );
            return false;
        }
    }

    // Everything below this point either mutates state or is an invariant that cannot be
    // recovered from, so every check that can legitimately fail runs first and a refused
    // unregistration leaves the class exactly as it was.

    // Hard invariant: live instance records hold FClassInfo* pointers, so metadata must never be freed while instances survive
    auto FailIfInstancesRemain = [&]() -> bool
    {
        if (ClassInfo->LiveInstanceCount != 0)
        {
            TELOS_LOG(
                LogCore,
                Fatal,
                "[ObjectRegistry] Cannot unregister '{}': {} live instances remain.",
                Name.CStr(),
                ClassInfo->LiveInstanceCount
            );
            return true;
        }
        return false;
    };

    if (FailIfInstancesRemain())
    {
        return false;
    }

    // Default subobjects of this class that sit inside other classes' default objects:
    //  - same module: that module is unloading too, so we can release those default objects ourselves
    //    (no need for a perfect unregister order inside one module)
    //  - other module: that module still uses our code. Refuse.
    std::vector<FClassInfo*> SameModuleOwners;
    const FClassInfo* ForeignOwner = nullptr;
    if (ClassInfo->DefaultSubobjectCount != 0)
    {
        for (const auto& Pair : LiveInstances)
        {
            const FLiveInstanceRecord& Record = Pair.second;
            if (Record.Kind != EInstanceKind::DefaultSubobject || Record.ClassInfo != ClassInfo || !Record.OwnerClass)
            {
                continue;
            }

            if (Record.OwnerClass->GetOwningModule() == ClassInfo->GetOwningModule())
            {
                if (std::find(SameModuleOwners.begin(), SameModuleOwners.end(), Record.OwnerClass) == SameModuleOwners.end())
                {
                    SameModuleOwners.push_back(Record.OwnerClass);
                }
            }
            else
            {
                ForeignOwner = Record.OwnerClass;
            }
        }
    }

    if (ForeignOwner)
    {
        TELOS_LOG(
            LogCore,
            Fatal,
            "[ObjectRegistry] Cannot unregister '{}': the default object of '{}' (module '{}') still owns {} object(s) of this class. Unload that module first.",
            Name.CStr(),
            ForeignOwner->GetName().CStr(),
            ForeignOwner->GetOwningModule().CStr(),
            ClassInfo->DefaultSubobjectCount
        );
        return false;
    }

    // Destroy default objects BEFORE removing any metadata. This also destroys the default subobjects they own.
    for (FClassInfo* Owner : SameModuleOwners)
    {
        DestroyClassDefaultObject(*Owner);
    }
    DestroyClassDefaultObject(*ClassInfo);

    // Anything still counted now was moved out of its default object, or is corrupted accounting
    if (FailIfInstancesRemain())
    {
        return false;
    }
    if (ClassInfo->DefaultSubobjectCount != 0)
    {
        TELOS_LOG(
            LogCore,
            Fatal,
            "[ObjectRegistry] Corrupted default subobject accounting for '{}': {} remain after destroying default objects.",
            Name.CStr(),
            ClassInfo->DefaultSubobjectCount
        );
        return false;
    }

    // Invalidate non-owning class handles before the map frees this node.
    RegisteredClasses.Remove(ClassInfo);
    Classes.Remove(Name);
    AdvanceClassRegistryEpoch();
    ResolveSuperClasses();
    TELOS_LOG(LogCore, Info, "[ObjectRegistry] Unregistered: {}", Name.CStr());
    return true;
}

bool FObjectRegistry::CanUnregisterModuleClasses(const FString& ModuleName) const
{
    CheckGameThread("CanUnregisterModuleClasses");

    for (const auto& Pair : Classes)
    {
        const FClassInfo& ClassInfo = Pair.second;
        if (ClassInfo.GetOwningModule() != ModuleName)
        {
            continue;
        }

        // A subclass in another module stores this FClassInfo* in SuperClass. Removing the base
        // would leave that subclass pointing at freed metadata while its code stays loaded.
        // A subclass in this module is leaving in the same pass, so it only delays the base.
        for (const auto& OtherPair : Classes)
        {
            const FClassInfo& Other = OtherPair.second;
            if (Other.SuperClass == &ClassInfo && Other.GetOwningModule() != ModuleName)
            {
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[ObjectRegistry] Class '{}' of module '{}' cannot be unregistered: subclass '{}' (module '{}') is still registered.",
                    ClassInfo.GetName().CStr(),
                    ModuleName.CStr(),
                    Other.GetName().CStr(),
                    Other.GetOwningModule().CStr()
                );
                return false;
            }
        }

        // Default subobjects of this class that sit inside another module's default object keep
        // this class's code alive. Those owned by this module's own default objects are destroyed
        // by UnregisterClass() itself.
        if (ClassInfo.DefaultSubobjectCount != 0)
        {
            for (const auto& RecordPair : LiveInstances)
            {
                const FLiveInstanceRecord& Record = RecordPair.second;
                if (Record.Kind != EInstanceKind::DefaultSubobject ||
                    Record.ClassInfo != &ClassInfo ||
                    !Record.OwnerClass)
                {
                    continue;
                }

                if (Record.OwnerClass->GetOwningModule() != ModuleName)
                {
                    TELOS_LOG(
                        LogCore,
                        Warning,
                        "[ObjectRegistry] Class '{}' of module '{}' cannot be unregistered: the default object of '{}' (module '{}') still owns {} object(s) of this class.",
                        ClassInfo.GetName().CStr(),
                        ModuleName.CStr(),
                        Record.OwnerClass->GetName().CStr(),
                        Record.OwnerClass->GetOwningModule().CStr(),
                        ClassInfo.DefaultSubobjectCount
                    );
                    return false;
                }
            }
        }
    }

    return true;
}

bool FObjectRegistry::UnregisterModuleClasses(const FString& ModuleName)
{
    CheckGameThread("UnregisterModuleClasses");

    // Registration order inside one module is not guaranteed, so a base may be seen before its
    // subclass. Retry until a pass makes no progress, exactly like FModuleClassRegistry::UnregisterAll().
    // Anything still blocked then belongs to another loaded module.
    while (true)
    {
        TArray<FString> Pending;
        for (const auto& Pair : Classes)
        {
            if (Pair.second.GetOwningModule() == ModuleName)
            {
                Pending.Add(Pair.first);
            }
        }

        if (Pending.IsEmpty())
        {
            return true;
        }

        bool bProgress = false;
        for (const FString& Name : Pending)
        {
            if (!Classes.Find(Name))
            {
                bProgress = true;   // removed by an earlier entry in this pass
                continue;
            }

            if (UnregisterClass(Name, ModuleName))
            {
                bProgress = true;
            }
        }

        if (!bProgress)
        {
            return false;
        }
    }
}

void FObjectRegistry::DestroyClassDefaultObject(FClassInfo& Info)
{
    RObject* CDO = std::exchange(Info.ClassDefaultObject, nullptr);
    if (!CDO)
    {
        return;
    }

    if (Info.CdoDeleter)
    {
        Info.CdoDeleter(CDO);
    }
    else
    {
        delete CDO;
    }

    // Only explicitly reparented non-template children may survive a CDO teardown.
    // A template subobject has immutable ownership and must have been destroyed with the CDO.
    for (auto& Pair : LiveInstances)
    {
        FLiveInstanceRecord& Record = Pair.second;
        if (Record.Kind != EInstanceKind::DefaultSubobject || Record.OwnerClass != &Info)
            continue;

        if (Record.bIsTemplateObject)
        {
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Template subobject '{}' survived destruction of CDO '{}'.",
                Record.Instance ? Record.Instance->GetDefaultSubobjectName().CStr() : "<missing>",
                Info.GetPath().CStr());
            continue;
        }

        Record.Kind = EInstanceKind::Ordinary;
        Record.OwnerClass = nullptr;
        if (Record.Instance)
        {
            Record.Instance->DefaultSubobjectName = FString();
            Record.Instance->TemplateObject = nullptr;
        }
        --Record.ClassInfo->DefaultSubobjectCount;
        ++Record.ClassInfo->LiveInstanceCount;
    }
}

int32_t FObjectRegistry::DestroyUnownedDefaultSubobjects(FCdoBuildContext& Context, const RObject* Root)
{
    int32_t Destroyed = 0;
    for (const uint64_t ID : Context.CreatedIDs)
    {
        const FLiveInstanceRecord* Record = LiveInstances.Find(ID);
        if (!Record)
        {
            continue; // already destroyed together with its owner
        }

        RObject* Object = Record->Instance;
        if (Root && IsOwnedBy(Object, Root))
        {
            continue;
        }

        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] '{}' was created while constructing the default object of '{}' but is not owned by it. Destroying it.",
            Record->ClassInfo->GetName().CStr(),
            Context.OwnerClass->GetName().CStr()
        );
        delete Object; // ~RObject unregisters it
        ++Destroyed;
    }
    return Destroyed;
}

void FObjectRegistry::ResolveSuperClasses()
{
    for (auto& Pair : Classes)
    {
        FClassInfo& Info = Pair.second;
        Info.SuperClass = !Info.SuperClassName.IsEmpty() ? FindClass(Info.SuperClassName) : nullptr;
    }
}

RObject* FObjectRegistry::ConstructInternal(
    FClassInfo* Info,
    RObject* InOuter,
    const RObject* TemplateObject,
    const FString& DefaultSubobjectName,
    FClassInfo* DefaultSubobjectOwnerClass)
{
    if (!Info || !Info->Factory)
        return nullptr;

    if (std::find(GActiveConstructorClasses.begin(), GActiveConstructorClasses.end(), Info) !=
        GActiveConstructorClasses.end())
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Recursive constructor cycle detected while constructing '{}'.",
            Info->GetPath().CStr());
        if (ActiveCdoContext)
            ActiveCdoContext->bFailed = true;
        if (ActiveInstancingContext)
            ActiveInstancingContext->bFailed = true;
        return nullptr;
    }

    // Ordinary roots own a fresh context. A default subobject declared while building a CDO
    // also needs a nested context when it is initialized from its own class CDO; its children
    // then share that context so references can be remapped across the complete subtree.
    const bool bOwnInstancingContext =
        !ActiveInstancingContext &&
        (DefaultSubobjectName.IsEmpty() || (ActiveCdoContext && TemplateObject != nullptr));
    FDefaultSubobjectInstancingContext LocalInstancingContext;
    if (bOwnInstancingContext)
    {
        if (!Info->ClassDefaultObject)
        {
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Cannot construct '{}': its CDO has not been completed.",
                Info->GetPath().CStr());
            return nullptr;
        }
        LocalInstancingContext.OwnerClass = Info;
    }

    FDefaultSubobjectInstancingContext* Context =
        bOwnInstancingContext ? &LocalInstancingContext : ActiveInstancingContext;

    RObject* Instance = nullptr;
    try
    {
        TScopedValue<FDefaultSubobjectInstancingContext*> ContextScope(ActiveInstancingContext, Context);
        TScopedValue<FClassInfo*> OwnerScope(
            ActiveDefaultSubobjectOwnerClass,
            DefaultSubobjectOwnerClass
                ? DefaultSubobjectOwnerClass
                : (bOwnInstancingContext ? Info : ActiveDefaultSubobjectOwnerClass));
        TScopedValue<const RObject*> TemplateScope(
            ActiveConstructionTemplate,
            TemplateObject ? TemplateObject :
                (bOwnInstancingContext ? Info->ClassDefaultObject : nullptr));
        TScopedValue<FString> NameScope(ActiveDefaultSubobjectName, DefaultSubobjectName);
        TScopedValue<FClassInfo*> ClassScope(ActiveConstructingClass, Info);
        TScopedValue<RObject*> SiteScope(ActiveConstructionSite, nullptr);
        TScopedValue<int32_t> ConstructorScope(
            ActiveConstructorDepth, ActiveConstructorDepth + 1);
        FScopedConstructorClass ConstructorClassScope(Info);
        Instance = Info->Factory();
    }
    catch (...)
    {
        if (ActiveCdoContext)
            ActiveCdoContext->bFailed = true;
        if (ActiveInstancingContext)
            ActiveInstancingContext->bFailed = true;
        throw;
    }

    // Keep the instancing context active while the new hierarchy is attached and initialized.
    // SetOuter uses it to defer externally visible Outer-change callbacks until defaults and
    // template-reference remapping are complete.
    TScopedValue<FDefaultSubobjectInstancingContext*> CompletionContextScope(
        ActiveInstancingContext, Context);

    if (Instance && InOuter)
    {
        Instance->SetOuter(InOuter);
        if (Instance->GetOuter() != InOuter)
        {
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Failed to attach '{}' to its requested Outer.",
                Info->GetPath().CStr());
            DestroyObject(Instance);
            Instance = nullptr;
        }
    }

    if (!Instance)
    {
        if (ActiveCdoContext && !DefaultSubobjectName.IsEmpty())
            ActiveCdoContext->bFailed = true;
        if (ActiveInstancingContext && !DefaultSubobjectName.IsEmpty())
            ActiveInstancingContext->bFailed = true;
        return nullptr;
    }

    if (!bOwnInstancingContext)
    {
        // CDO-owned template children are registered individually while the CDO tree is
        // built. Live default subobjects are registered together after the complete mapping
        // has been built, avoiding duplicate function-address entries.
        if (!ActiveInstancingContext)
            RegisterFunctionInstanceAddresses(Instance);
        return Instance;
    }

    if (LocalInstancingContext.bFailed ||
        !ValidateDefaultSubobjectTree(Info->ClassDefaultObject, Instance) ||
        !ApplyTemplateDefaults(LocalInstancingContext))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Failed to instantiate the CDO template for '{}'.",
            Info->GetPath().CStr());
        DestroyObject(Instance);
        return nullptr;
    }

    TScopedValue<FDefaultSubobjectInstancingContext*> DisableContext(
        ActiveInstancingContext, nullptr);
    TScopedValue<FClassInfo*> DisableOwner(ActiveDefaultSubobjectOwnerClass, nullptr);

    // Install every instance-specific function address before any callback can invoke a
    // reflected function on a sibling/default subobject.
    for (const auto& Pair : LocalInstancingContext.Pairs)
        RegisterFunctionInstanceAddresses(Pair.Instance);

    // A default subobject being assembled inside a CDO is itself a template object. Its
    // class CDO has supplied the defaults, but no runtime Outer-change or PostConstruct
    // callbacks may run anywhere in the template hierarchy.
    if (ActiveCdoContext)
        return Instance;

    // The pair list is parent-first (the owner is registered before its constructor creates
    // subobjects). Notify and initialize in that order after the complete hierarchy is ready.
    for (const auto& Pair : LocalInstancingContext.Pairs)
    {
        // Both callbacks may create runtime children. Give the object whose lifecycle is
        // being completed as the implicit NewObject() Outer.
        TScopedValue<RObject*> LifecycleSite(ActiveConstructionSite, Pair.Instance);
        if (Pair.Instance->GetOuter())
            Pair.Instance->OnOuterChanged(nullptr, Pair.Instance->GetOuter());

        Pair.Instance->PostConstruct();
    }
    return Instance;
}

RObject* FObjectRegistry::CreateDefaultSubobject(
    const FString& Name,
    const FClassInfo* RequiredBaseClass)
{
    CheckGameThread("CreateDefaultSubobject");
    if (ActiveConstructorDepth <= 0)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] CreateDefaultSubobject('{}') is only valid inside a C++ constructor.",
            Name.CStr());
        return nullptr;
    }

    RObject* Owner = ActiveConstructionSite;
    if (Name.IsEmpty() || !Owner ||
        !IsRegisteredInstance(Owner) ||
        !RequiredBaseClass || !IsRegisteredClass(RequiredBaseClass))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Cannot create default subobject '{}': invalid name, owner, or class.",
            Name.CStr());
        if (ActiveCdoContext)
            ActiveCdoContext->bFailed = true;
        if (ActiveInstancingContext)
            ActiveInstancingContext->bFailed = true;
        return nullptr;
    }

    FClassInfo* TargetClass = nullptr;
    const RObject* TemplateChild = nullptr;
    FClassInfo* OwnerClass = nullptr;
    RObject* ExistingChild = Owner->FindDefaultSubobject(Name);

    if (ActiveInstancingContext)
    {
        const RObject* TemplateOwner = Owner->GetTemplateObject();
        if (TemplateOwner && TemplateOwner->IsDefaultSubobjectSuppressed(Name))
            return nullptr;

        TemplateChild = TemplateOwner ? TemplateOwner->FindDefaultSubobject(Name) : nullptr;
        if (!TemplateChild || !TemplateChild->GetClass() ||
            !TemplateChild->GetClass()->IsChildOf(RequiredBaseClass))
        {
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Default subobject '{}' is not declared compatibly by the CDO template of '{}'.",
                Name.CStr(), Owner->GetClassName());
            ActiveInstancingContext->bFailed = true;
            return nullptr;
        }

        TargetClass = Classes.Find(TemplateChild->GetClass()->GetName());
        OwnerClass = ActiveDefaultSubobjectOwnerClass;

        // Base and derived constructors both declare the same inherited name. The base
        // declaration creates the final template-selected concrete type; the derived
        // declaration resolves to that same live object rather than allocating a duplicate.
        if (ExistingChild)
        {
            if (ExistingChild->GetTemplateObject() == TemplateChild &&
                ExistingChild->GetClass() == TemplateChild->GetClass() &&
                ExistingChild->GetClass()->IsChildOf(RequiredBaseClass))
                return ExistingChild;

            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Conflicting live declarations for default subobject '{}'.",
                Name.CStr());
            ActiveInstancingContext->bFailed = true;
            return nullptr;
        }
    }
    else if (ActiveCdoContext)
    {
        TargetClass = Classes.Find(RequiredBaseClass->GetName());
        OwnerClass = ActiveCdoContext->OwnerClass;
        if (TargetClass && !TargetClass->ClassDefaultObject &&
            !CompleteClassRegistration(TargetClass->GetName()))
        {
            ActiveCdoContext->bFailed = true;
            return nullptr;
        }
        TemplateChild = TargetClass ? TargetClass->ClassDefaultObject : nullptr;
        if (!TemplateChild)
        {
            ActiveCdoContext->bFailed = true;
            return nullptr;
        }

        if (ExistingChild)
        {
            // A repeated declaration of the same type resolves to the existing template.
            // A more-derived component type replaces it. This works across the C++ base
            // constructor chain, whose individual constructor bodies are not separately
            // observable by the runtime factory.
            if (RequiredBaseClass == ExistingChild->GetClass())
                return ExistingChild;

            if (!RequiredBaseClass->IsChildOf(ExistingChild->GetClass()))
            {
                TELOS_LOG(LogCore, Error,
                    "[ObjectRegistry] Default subobject '{}' can only be replaced by a subclass of '{}'.",
                    Name.CStr(), ExistingChild->GetClass()->GetPath().CStr());
                ActiveCdoContext->bFailed = true;
                return nullptr;
            }

            if (TargetClass->GetTypeInfo()->Metadata.Has("Abstract"))
            {
                ActiveCdoContext->bFailed = true;
                TELOS_LOG(LogCore, Error,
                    "[ObjectRegistry] Cannot replace default subobject '{}' with abstract class '{}'.",
                    Name.CStr(), TargetClass->GetPath().CStr());
                return nullptr;
            }

            const FString PreviousName = ExistingChild->DefaultSubobjectName;
            ExistingChild->DefaultSubobjectName = FString();
            Owner->SuppressedDefaultSubobjectNames.Remove(Name);

            RObject* ReplacementObject =
                ConstructInternal(TargetClass, Owner, TemplateChild, Name, OwnerClass);
            if (!ReplacementObject)
            {
                ExistingChild->DefaultSubobjectName = PreviousName;
                ActiveCdoContext->bFailed = true;
                return nullptr;
            }

            std::unordered_map<const RObject*, RObject*> Replacements;
            CollectDefaultSubobjectReplacements(ExistingChild, ReplacementObject, Replacements);
            if (!RemapDefaultSubobjectReferences(Owner, Replacements))
            {
                // The CDO build is now invalid. Keep both allocations alive until the failed
                // CDO tree is torn down: remapping may already have updated some reflected
                // references, so destroying either side here could leave dangling pointers.
                ActiveCdoContext->bFailed = true;
                TELOS_LOG(LogCore, Error,
                    "[ObjectRegistry] Could not remap reflected references while replacing default subobject '{}'.",
                    Name.CStr());
                return nullptr;
            }

            DestroyTemplateSubobject(ExistingChild);
            return ReplacementObject;
        }

        Owner->SuppressedDefaultSubobjectNames.Remove(Name);
    }
    else
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] CreateDefaultSubobject('{}') has no CDO or template-instancing context.",
            Name.CStr());
        return nullptr;
    }

    if (!TargetClass || TargetClass->GetTypeInfo()->Metadata.Has("Abstract") || !OwnerClass)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Cannot instantiate default subobject '{}' of class '{}'.",
            Name.CStr(), RequiredBaseClass->GetPath().CStr());
        if (ActiveCdoContext)
            ActiveCdoContext->bFailed = true;
        if (ActiveInstancingContext)
            ActiveInstancingContext->bFailed = true;
        return nullptr;
    }

    return ConstructInternal(TargetClass, Owner, TemplateChild, Name, OwnerClass);
}

bool FObjectRegistry::DoNotCreateDefaultSubobject(const FString& Name)
{
    CheckGameThread("DoNotCreateDefaultSubobject");
    if (ActiveConstructorDepth <= 0)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] DoNotCreateDefaultSubobject('{}') is only valid inside a C++ constructor.",
            Name.CStr());
        return false;
    }

    RObject* Owner = ActiveConstructionSite;
    if (Name.IsEmpty() || !Owner ||
        !IsRegisteredInstance(Owner))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Cannot suppress default subobject '{}': invalid name or owner.",
            Name.CStr());
        if (ActiveCdoContext)
            ActiveCdoContext->bFailed = true;
        if (ActiveInstancingContext)
            ActiveInstancingContext->bFailed = true;
        return false;
    }

    if (ActiveInstancingContext)
    {
        const RObject* TemplateOwner = Owner->GetTemplateObject();
        // The final derived CDO is authoritative. A base suppression is ignored if a
        // further-derived class reintroduced the name; otherwise the suppression is replayed.
        if (TemplateOwner &&
            (TemplateOwner->FindDefaultSubobject(Name) ||
             TemplateOwner->IsDefaultSubobjectSuppressed(Name)))
            return true;

        ActiveInstancingContext->bFailed = true;
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Suppression of '{}' is not present in the final CDO template of '{}'.",
            Name.CStr(), Owner->GetClassName());
        return false;
    }

    if (!ActiveCdoContext)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] DoNotCreateDefaultSubobject('{}') has no CDO or template-instancing context.",
            Name.CStr());
        return false;
    }

    if (RObject* ExistingChild = Owner->FindDefaultSubobject(Name))
    {
        std::unordered_map<const RObject*, RObject*> Replacements;
        CollectDefaultSubobjectReplacements(ExistingChild, nullptr, Replacements);
        if (!RemapDefaultSubobjectReferences(Owner, Replacements))
        {
            ActiveCdoContext->bFailed = true;
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Could not clear reflected references while suppressing default subobject '{}'.",
                Name.CStr());
            return false;
        }

        ExistingChild->DefaultSubobjectName = FString();
        DestroyTemplateSubobject(ExistingChild);
    }

    if (!Owner->SuppressedDefaultSubobjectNames.Contains(Name))
        Owner->SuppressedDefaultSubobjectNames.Add(Name);
    return true;
}

RObject* FObjectRegistry::ConstructObjectOfClass(const FClassInfo* Class, RObject* InOuter, const FClassInfo* RequiredBaseClass)
{
    CheckGameThread("ConstructObjectOfClass");

    if (ActiveConstructorDepth > 0)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] NewObject/registry construction is prohibited inside a C++ constructor. "
            "Use CreateDefaultSubobject() for constructor-declared objects.");
        if (ActiveCdoContext)
            ActiveCdoContext->bFailed = true;
        if (ActiveInstancingContext)
            ActiveInstancingContext->bFailed = true;
        return nullptr;
    }

    // Class handles are non-owning registry addresses. Establish membership by address before
    // reading any field: a caller may be holding a stale pointer after module unregistration.
    FClassInfo* Info = nullptr;
    if (Class)
    {
        for (auto& Pair : Classes)
        {
            if (&Pair.second == Class)
            {
                Info = &Pair.second;
                break;
            }
        }
    }

    FClassInfo* RequiredBase = nullptr;
    if (RequiredBaseClass)
    {
        for (auto& Pair : Classes)
        {
            if (&Pair.second == RequiredBaseClass)
            {
                RequiredBase = &Pair.second;
                break;
            }
        }
    }

    // Validate handles before error reporting so arbitrary caller-supplied addresses are never
    // dereferenced, including when the caller also omitted the outer.
    if (!InOuter)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Refusing to construct '{}' without an outer. NewObject<T>() picks an owner from context; nothing may be created without one.",
            Info ? Info->GetName().CStr() : "<invalid class handle>"
        );
        return nullptr;
    }
    if (!IsRegisteredInstance(InOuter))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Refusing to construct an object with an unregistered outer.");
        return nullptr;
    }

    if (!Info || !Info->Factory)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Refusing to construct a class: the supplied class handle is null, stale, or not constructible."
        );
        return nullptr;
    }

    if (!RequiredBase)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Typed construction rejected for '{}': target base class is not registered.",
            Info->GetName().CStr()
        );
        return nullptr;
    }

    if (!Info->IsChildOf(RequiredBase))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Type mismatch: requested '{}' is not a child of '{}'.",
            Info->GetName().CStr(),
            RequiredBase->GetName().CStr()
        );
        return nullptr;
    }

    // Abstract reflected classes still receive class default objects during
    // registration, but they are never valid runtime construction targets.
    // Enforce the metadata contract here so every construction path (typed,
    // name-based and deserialization) observes the same rule.
    if (Info->GetTypeInfo()->Metadata.Has("Abstract"))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Refusing to construct abstract class '{}'.",
            Info->GetName().CStr()
        );
        return nullptr;
    }

    return ConstructInternal(Info, InOuter);
}

RObject* FObjectRegistry::ConstructObjectOfType(const FString& Name, RObject* InOuter, const FClassInfo* RequiredBaseClass)
{
    CheckGameThread("ConstructObjectOfType");

    if (!InOuter)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Refusing to construct '{}' without an outer. NewObject<T>() picks an owner from context; nothing may be created without one.",
            Name.CStr()
        );
        return nullptr;
    }

    if (!RequiredBaseClass)
    {
        TELOS_LOG(LogCore, Error, "[ObjectRegistry] Typed construction rejected for '{}': target base class is not registered.", Name.CStr());
        return nullptr;
    }

    FClassInfo* Info = Classes.Find(Name);
    if (!Info || !Info->Factory)
    {
        TELOS_LOG(LogCore, Error, "[ObjectRegistry] Failed to construct unknown class: {}", Name.CStr());
        return nullptr;
    }

    return ConstructObjectOfClass(Info, InOuter, RequiredBaseClass);
}

RObject* FObjectRegistry::ConstructObjectByName(const FString& Name, RObject* InOuter)
{
    CheckGameThread("ConstructObjectByName");

    if (!InOuter)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Refusing to construct '{}' without an outer. NewObject<T>() picks an owner from context; nothing may be created without one.",
            Name.CStr()
        );
        return nullptr;
    }

    FClassInfo* Info = Classes.Find(Name);
    if (!Info || !Info->Factory)
    {
        TELOS_LOG(LogCore, Error, "[ObjectRegistry] Failed to construct unknown class: {}", Name.CStr());
        return nullptr;
    }

    // Keep name-based construction on the same validation path as typed
    // construction. In particular, Abstract metadata must not be bypassable
    // merely because the caller supplied a class name.
    return ConstructObjectOfClass(Info, InOuter, Info);
}

const RObject* FObjectRegistry::GetCDO(const FString& Name) const
{
    CheckGameThread("GetCDO");
    const FClassInfo* Info = Classes.Find(Name);
    return Info ? Info->ClassDefaultObject : nullptr;
}

const FClassInfo* FObjectRegistry::FindClass(const FString& Name) const
{
    CheckGameThread("FindClass");
    return Classes.Find(Name);
}

TArray<const FClassInfo*> FObjectRegistry::GetDerivedClasses(const FClassInfo* BaseClass) const
{
    CheckGameThread("GetDerivedClasses");

    TArray<const FClassInfo*> Result;
    if (!BaseClass || !IsRegisteredClass(BaseClass))
        return Result;

    for (const auto& Pair : Classes)
        if (Pair.second.IsChildOf(BaseClass))
            Result.Add(&Pair.second);

    // TMap iteration order is intentionally unspecified. Stable class-name ordering makes
    // subsystem construction and teardown reproducible across runs and platforms.
    if (Result.Num() > 1)
    {
        std::sort(Result.GetData(), Result.GetData() + Result.Num(),
            [](const FClassInfo* Left, const FClassInfo* Right)
            {
                return std::strcmp(Left->GetName().CStr(), Right->GetName().CStr()) < 0;
            });
    }
    return Result;
}

bool FObjectRegistry::IsRegisteredClass(const FClassInfo* Class) const
{
    CheckGameThread("IsRegisteredClass");

    // Pointer hashing validates identity without dereferencing a potentially stale handle.
    return Class && RegisteredClasses.Contains(Class);
}

const FClassInfo* FObjectRegistry::FindClassByPath(const FString& Path) const
{
    CheckGameThread("FindClassByPath");

    const FTypeInfoHandle Type = FReflectionRegistry::Get().FindTypeByPathHandle(Path);
    return Type ? Classes.Find(Type->Name) : nullptr;
}

const FClassInfo* FObjectRegistry::ResolveClass(const FString& PathOrName) const
{
    CheckGameThread("ResolveClass");

    if (PathOrName.IsEmpty())
    {
        return nullptr;
    }

    // A canonical path is unambiguous even when a type name could also look like one, so it
    // wins. A configured value that is not a path is normally the compiler-qualified name.
    if (const FClassInfo* ByPath = FindClassByPath(PathOrName))
    {
        return ByPath;
    }
    return FindClass(PathOrName);
}


bool FObjectRegistry::HasLiveInstancesForModule(const FString& ModuleName, int32_t* OutCount) const
{
    CheckGameThread("HasLiveInstancesForModule");

    int32_t Total = 0;
    bool bHasDefaultSubobjects = false;
    for (const auto& Pair : Classes)
    {
        if (Pair.second.GetOwningModule() == ModuleName)
        {
            Total += Pair.second.LiveInstanceCount;
            bHasDefaultSubobjects = bHasDefaultSubobjects || Pair.second.DefaultSubobjectCount != 0;
        }
    }

    // Default subobjects only block the module if another module's default object holds them
    if (bHasDefaultSubobjects)
    {
        for (const auto& Pair : LiveInstances)
        {
            const FLiveInstanceRecord& Record = Pair.second;
            if (Record.Kind == EInstanceKind::DefaultSubobject
                && Record.ClassInfo && Record.ClassInfo->GetOwningModule() == ModuleName
                && (!Record.OwnerClass || Record.OwnerClass->GetOwningModule() != ModuleName))
            {
                ++Total;
            }
        }
    }

    if (OutCount)
    {
        *OutCount = Total;
    }
    return Total > 0;
}

void FObjectRegistry::RegisterInstance(uint64_t UniqueID, RObject* Instance)
{
    CheckGameThread("RegisterInstance");
    FClassInfo* TargetClass = std::exchange(ActiveConstructingClass, nullptr);

    if (!TargetClass || UniqueID == 0 || !Instance)
    {
        TELOS_LOG(LogCore, Fatal,
            "[ObjectRegistry] Invalid object construction. Objects may only be created through the object registry.");
        return;
    }

    Instance->ClassInfo = TargetClass;
    Instance->DefaultSubobjectName = ActiveDefaultSubobjectName;
    Instance->TemplateObject = const_cast<RObject*>(ActiveConstructionTemplate);
    Instance->bIsTemplateObject = ActiveCdoContext != nullptr;

    if (ActiveInstancingContext && ActiveConstructionTemplate)
    {
        const auto Inserted = ActiveInstancingContext->InstancesByTemplate.emplace(
            ActiveConstructionTemplate, Instance);
        if (!Inserted.second)
            ActiveInstancingContext->bFailed = true;
        else
            ActiveInstancingContext->Pairs.push_back({ ActiveConstructionTemplate, Instance });
    }

    ActiveConstructionSite = Instance;
    if (ActiveGraphLoadInstances)
        ActiveGraphLoadInstances->Add(UniqueID);

    FLiveInstanceRecord Record;
    Record.Instance = Instance;
    InstanceIDsByAddress.Add(Instance, UniqueID);
    Record.ClassInfo = TargetClass;
    Record.bIsTemplateObject = Instance->bIsTemplateObject;

    if (ActiveCdoContext)
    {
        if (!ActiveCdoContext->Root)
        {
            ActiveCdoContext->Root = Instance;
            Record.Kind = EInstanceKind::ClassDefaultObject;
            LiveInstances.Add(UniqueID, Record);
            return;
        }

        if (Instance->DefaultSubobjectName.IsEmpty())
            ActiveCdoContext->bFailed = true;
        Record.Kind = EInstanceKind::DefaultSubobject;
        Record.OwnerClass = ActiveCdoContext->OwnerClass;
        LiveInstances.Add(UniqueID, Record);
        ++TargetClass->DefaultSubobjectCount;
        ActiveCdoContext->CreatedIDs.push_back(UniqueID);
        return;
    }

    if (!Instance->DefaultSubobjectName.IsEmpty())
    {
        Record.Kind = EInstanceKind::DefaultSubobject;
        Record.OwnerClass = ActiveDefaultSubobjectOwnerClass;
        if (!Record.OwnerClass && ActiveInstancingContext)
            ActiveInstancingContext->bFailed = true;
        ++TargetClass->DefaultSubobjectCount;
    }
    else
    {
        Record.Kind = EInstanceKind::Ordinary;
        ++TargetClass->LiveInstanceCount;
    }

    if (!Record.bIsTemplateObject)
    {
        Instance->PersistentID = GeneratePersistentObjectID(PersistentInstances);
        PersistentInstances.Add(Instance->PersistentID, Instance);
    }

    LiveInstances.Add(UniqueID, Record);
}

void FObjectRegistry::RegisterFunctionInstanceAddresses(RObject* Instance)
{
    CheckGameThread("RegisterFunctionInstanceAddresses");
    if (!Instance)
        return;

    FLiveInstanceRecord* Record = LiveInstances.Find(Instance->GetUniqueID());
    if (!Record || Record->Instance != Instance || !Record->ClassInfo)
        return;

    // The factory has returned, so virtual dispatch now yields the complete-object
    // address. Walk the registered superclass chain using compiler-generated casts
    // and index each subobject address for safe inherited-function invocation.
    void* Address = Instance->GetReflectionAddress();
    FClassInfo* Current = Record->ClassInfo;
    while (Address && Current)
    {
        FunctionInstances.Add(Address, Instance->GetUniqueID());
        Record->FunctionInstanceAddresses.Add(Address);

        if (!Current->SuperClass)
            break;

        Address = Current->GetSuperAddress(Address);
        Current = const_cast<FClassInfo*>(Current->SuperClass);
    }
}

void FObjectRegistry::UnregisterInstance(uint64_t UniqueID)
{
    CheckGameThread("UnregisterInstance");
    if (UniqueID == 0)
    {
        return;
    }

    FLiveInstanceRecord* Record = LiveInstances.Find(UniqueID);
    if (!Record)
    {
        return;
    }

    if (Record->Instance)
        InstanceIDsByAddress.Remove(Record->Instance);
    
    // If the object died while it was still the construction site (a constructor threw), nothing
    // may keep handing it out as an owner.
    if (Record->Instance == ActiveConstructionSite)
    {
        ActiveConstructionSite = nullptr;
    }

    int32_t* Counter = nullptr;
    if (Record->ClassInfo)
    {
        switch (Record->Kind)
        {
        case EInstanceKind::Ordinary:
            Counter = &Record->ClassInfo->LiveInstanceCount;
            break;
        case EInstanceKind::DefaultSubobject:
            Counter = &Record->ClassInfo->DefaultSubobjectCount;
            break;
        case EInstanceKind::ClassDefaultObject:
            break; // never counted
        }
    }

    if (Counter)
    {
        if (*Counter <= 0)
        {
            TELOS_LOG(
                LogCore,
                Fatal,
                "[ObjectRegistry] Corrupted live instance accounting for '{}': count is already {}.",
                Record->ClassInfo->GetName().CStr(),
                *Counter
            );
        }
        else
        {
            --(*Counter);
        }
    }
    for (const void* Address : Record->FunctionInstanceAddresses)
        FunctionInstances.Remove(Address);

    if (Record->Instance && !Record->Instance->PersistentID.IsEmpty())
        PersistentInstances.Remove(Record->Instance->PersistentID);

    LiveInstances.Remove(UniqueID);
}

RObject* FObjectRegistry::FindInstance(uint64_t UniqueID) const
{
    CheckGameThread("FindInstance");
    const FLiveInstanceRecord* Found = LiveInstances.Find(UniqueID);
    return Found ? Found->Instance : nullptr;
}

bool FObjectRegistry::IsRegisteredInstance(const RObject* Instance) const
{
    CheckGameThread("IsRegisteredInstance");
    if (!Instance)
        return false;
    const uint64_t* ID = InstanceIDsByAddress.Find(Instance);
    const FLiveInstanceRecord* Record = ID ? LiveInstances.Find(*ID) : nullptr;
    return Record && Record->Instance == Instance;
}

bool FObjectRegistry::IsObjectBeingDestroyed(const RObject* Instance) const
{
    CheckGameThread("IsObjectBeingDestroyed");
    if (!Instance)
        return false;

    const uint64_t* ID = InstanceIDsByAddress.Find(Instance);
    const FLiveInstanceRecord* Record = ID ? LiveInstances.Find(*ID) : nullptr;
    return Record && Record->Instance == Instance && Record->bIsBeingDestroyed;
}

void FObjectRegistry::ForEachLiveObject(const TFunction<void(RObject*)>& Visitor) const
{
    CheckGameThread("ForEachLiveObject");
    if (!Visitor)
        return;

    for (const auto& Pair : LiveInstances)
    {
        // Pending-destroy objects remain allocated while shared handles pin them.
        // Their reflected references are still live and must participate in audits.
        if (Pair.second.Instance)
            Visitor(Pair.second.Instance);
    }
}

int32_t FObjectRegistry::GetSharedReferenceCount(const RObject* Instance) const
{
    CheckGameThread("GetSharedReferenceCount");
    if (!Instance)
        return 0;

    const uint64_t* ID = InstanceIDsByAddress.Find(Instance);
    const FLiveInstanceRecord* Record = ID ? LiveInstances.Find(*ID) : nullptr;
    return Record && Record->Instance == Instance ? Record->SharedReferenceCount : 0;
}

uint64_t FObjectRegistry::FindUniqueID(const RObject* Instance) const
{
    CheckGameThread("FindUniqueID");
    if (!Instance)
        return 0;

    const uint64_t* ID = InstanceIDsByAddress.Find(Instance);
    const FLiveInstanceRecord* Record = ID ? LiveInstances.Find(*ID) : nullptr;
    return Record && Record->Instance == Instance ? *ID : 0;
}

bool FObjectRegistry::CanDestroyObjectTree(const RObject* Root, int32_t* OutPinnedCount) const
{
    CheckGameThread("CanDestroyObjectTree");
    int32_t Pinned = 0;
    if (!Root || !IsRegisteredInstance(Root))
    {
        if (OutPinnedCount) *OutPinnedCount = 0;
        return false;
    }

    TArray<const RObject*> Stack;
    Stack.Reserve(Root->GetChildren().Num() + 1);
    Stack.Add(Root);
    TSet<const RObject*> Visited;
    Visited.Reserve(Root->GetChildren().Num() + 1);
    while (!Stack.IsEmpty())
    {
        const RObject* Current = Stack[Stack.Num() - 1];
        Stack.RemoveAtSwap(Stack.Num() - 1);
        if (!Current || !Visited.Add(Current))
            continue;

        const uint64_t ID = FindUniqueID(Current);
        const FLiveInstanceRecord* Record = ID ? LiveInstances.Find(ID) : nullptr;
        if (!Record || Record->Instance != Current)
        {
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Refusing tree destruction because an Outer child is not registered.");
            return false;
        }
        if (Record->SharedReferenceCount > 0)
            ++Pinned;
        for (RObject* Child : Current->GetChildren())
            if (Child) Stack.Add(Child);
    }
    if (OutPinnedCount) *OutPinnedCount = Pinned;
    return Pinned == 0;
}

RObject* FObjectRegistry::FindObjectByPersistentID(const FString& PersistentID) const
{
    CheckGameThread("FindObjectByPersistentID");
    if (PersistentID.IsEmpty())
        return nullptr;

    RObject* const* Found = PersistentInstances.Find(PersistentID);
    if (!Found || !*Found)
        return nullptr;

    const FLiveInstanceRecord* Record = LiveInstances.Find((*Found)->GetUniqueID());
    return Record ? *Found : nullptr;
}

bool FObjectRegistry::RestorePersistentID(RObject* Instance, const FString& PersistentID)
{
    CheckGameThread("RestorePersistentID");
    if (PersistentID.IsEmpty() || !Instance)
        return false;

    const uint64_t RuntimeID = FindUniqueID(Instance);
    FLiveInstanceRecord* Record = LiveInstances.Find(RuntimeID);
    if (!Record || Record->Instance != Instance)
        return false;

    if (Record->bIsTemplateObject || Record->Kind == EInstanceKind::ClassDefaultObject)
        return false;

    if (Instance->PersistentID == PersistentID)
        return true;

    if (PersistentInstances.Find(PersistentID))
        return false;

    if (!Instance->PersistentID.IsEmpty())
        PersistentInstances.Remove(Instance->PersistentID);

    Instance->PersistentID = PersistentID;
    PersistentInstances.Add(Instance->PersistentID, Instance);
    return true;
}

void FObjectRegistry::DestroyTemplateSubobject(RObject* Object)
{
    CheckGameThread("DestroyTemplateSubobject");
    if (!Object)
        return;

    const uint64_t UniqueID = FindUniqueID(Object);
    FLiveInstanceRecord* Record = UniqueID ? LiveInstances.Find(UniqueID) : nullptr;
    if (!Record || Record->Instance != Object ||
        Record->Kind != EInstanceKind::DefaultSubobject || !Record->bIsTemplateObject)
        return;

    Object->BeginDestroy();
    delete Object;
}

RObject* FObjectRegistry::FindSharedInstance(uint64_t UniqueID) const
{
    CheckGameThread("FindSharedInstance");
    const FLiveInstanceRecord* Found = LiveInstances.Find(UniqueID);
    return Found ? Found->Instance : nullptr;
}

bool FObjectRegistry::AddSharedReference(uint64_t UniqueID)
{
    CheckGameThread("AddSharedReference");
    if (bShutdownExecuted)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Refused to acquire a shared object reference after object-runtime shutdown.");
        return false;
    }

    FLiveInstanceRecord* Record = LiveInstances.Find(UniqueID);
    if (!Record || !Record->Instance || Record->bIsBeingDestroyed ||
        Record->Kind == EInstanceKind::ClassDefaultObject || Record->bIsTemplateObject ||
        Record->Instance->IsA<RPackage>())
    {
        return false;
    }
    if (Record->SharedReferenceCount == std::numeric_limits<int32_t>::max())
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Refused to add a shared reference to object ID {}: reference count overflow.",
            UniqueID);
        return false;
    }
    ++Record->SharedReferenceCount;
    return true;
}

void FObjectRegistry::ReleaseSharedReference(uint64_t UniqueID)
{
    CheckGameThread("ReleaseSharedReference");
    if (UniqueID == 0)
        return;

    FLiveInstanceRecord* Record = LiveInstances.Find(UniqueID);
    if (!Record)
        return;

    if (Record->SharedReferenceCount <= 0)
    {
        TELOS_LOG(LogCore, Fatal,
            "[ObjectRegistry] Shared-reference accounting underflow for object ID {}.", UniqueID);
        return;
    }

    --Record->SharedReferenceCount;
}

RObject* FObjectRegistry::GetConstructionSite() const
{
    CheckGameThread("GetConstructionSite");
    return ActiveConstructionSite;
}

bool FObjectRegistry::IsClassDefaultObject(uint64_t UniqueID) const
{
    CheckGameThread("IsClassDefaultObject");
    const FLiveInstanceRecord* Found = LiveInstances.Find(UniqueID);
    return Found && Found->Kind == EInstanceKind::ClassDefaultObject;
}

// ==============================================================================
// Module package roots
// ==============================================================================

void FObjectRegistry::EnsureBootstrapClasses()
{
    if (bBootstrapClassesRegistered)
    {
        return;
    }

    // Bootstrap object types have a stable engine package identity independent of
    // the synthetic module name used to keep their implementation resident.
    if (!FModuleManager::Get().RegisterPermanentModuleLeaseDomain(FString(BootstrapModuleName)))
    {
        TELOS_LOG(LogCore, Fatal,
            "[ObjectRegistry] Failed to register the intrinsic metadata lease domain.");
        return;
    }

    if (!FReflectionRegistry::Get().RegisterModulePackage(
            FString(BootstrapModuleName), FString(RPackage::StaticPackagePath())))
    {
        TELOS_LOG(LogCore, Fatal,
            "[ObjectRegistry] Failed to register the intrinsic RObject package identity.");
        return;
    }

    // Set before registering: RegisterClass constructs a default object, and that constructor
    // may re-enter the registry.
    bBootstrapClassesRegistered = true;

    if (REGISTER_INTRINSIC_OBJECT_CLASS(RObject) == EClassRegistrationResult::Failed)
    {
        TELOS_LOG(
            LogCore,
            Fatal,
            "[ObjectRegistry] Failed to register the bootstrap class 'RObject'."
        );
        return;
    }

    if (REGISTER_INTRINSIC_OBJECT_CLASS(RPackage) == EClassRegistrationResult::Failed)
    {
        TELOS_LOG(
            LogCore,
            Fatal,
            "[ObjectRegistry] Failed to register the intrinsic package class '{}'.",
            RPackage::StaticClassName()
        );
        return;
    }

    // The intrinsic package is the namespace root for the object runtime's own
    // built-in types. It is process-resident and is not tied to the RObject
    // module's unloadable contribution table.
    FClassInfo* PackageClass = Classes.Find(RPackage::StaticClassName());
    RPackage* IntrinsicPackage = PackageClass
        ? static_cast<RPackage*>(ConstructInternal(PackageClass, nullptr))
        : nullptr;
    if (!IntrinsicPackage)
    {
        TELOS_LOG(LogCore, Fatal,
            "[ObjectRegistry] Failed to create the intrinsic RObject package.");
        return;
    }

    IntrinsicPackage->SetPackagePath(FString(RPackage::StaticPackagePath()));
    ModulePackages.Add(FString(BootstrapModuleName), IntrinsicPackage);
    PackagesByPath.Add(IntrinsicPackage->GetPackagePath(), IntrinsicPackage);
}

void FObjectRegistry::Shutdown()
{
    CheckGameThread("Shutdown");

    if (bShutdownExecuted)
    {
        return;
    }
    bShutdownExecuted = true;

    // Content package roots are owned by the object runtime, not by the module
    // that defines their asset classes. Release them before module packages so
    // contained asset instances no longer pin those classes during shutdown.
    TArray<RPackage*> ContentPackages;
    for (const auto& Pair : ContentPackagesByPath)
        ContentPackages.Add(Pair.second);
    for (RPackage* Package : ContentPackages)
    {
        if (Package && !DestroyContentPackage(Package))
        {
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Could not destroy content package '{}' during shutdown.",
                Package->GetPackagePath().CStr());
        }
    }

    // Resident modules intentionally remain mapped until process termination.
    // Their packages remain valid until this final object-runtime shutdown, while
    // nonresident modules must already have released their package roots.
    std::vector<FString> ResidentModules;
    FModuleManager& Modules = FModuleManager::Get();
    for (const auto& Pair : ModulePackages)
    {
        if (Modules.GetModuleLifetimePolicy(Pair.first) == EModuleLifetimePolicy::Resident)
        {
            ResidentModules.push_back(Pair.first);
        }
    }

    for (const FString& ModuleName : ResidentModules)
    {
        if (!ReleaseModuleObjects(ModuleName))
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ObjectRegistry] Could not release the package for resident module '{}'.",
                ModuleName.CStr()
            );
        }
    }

    // The bootstrap package is process-resident rather than a loaded module's
    // package. Destroy it after all module-owned package roots have been released.
    if (RPackage** BootstrapPackage = ModulePackages.Find(FString(BootstrapModuleName)))
    {
        RPackage* Package = *BootstrapPackage;
        ModulePackages.Remove(FString(BootstrapModuleName));
        if (Package)
        {
            PackagesByPath.Remove(Package->GetPackagePath());
        }
        if (Package)
        {
            DestroyObject(Package);
        }
    }

    // Packages that remain belong to a module whose teardown failed or whose
    // lifetime policy is unknown. Keep them alive through the audit, then drop
    // only the lookup table; their objects remain visible as shutdown survivors.
    for (const auto& Pair : ModulePackages)
    {
        const RPackage* Package = Pair.second;
        const EModuleLifetimePolicy Policy = Modules.GetModuleLifetimePolicy(Pair.first);
        const char* PolicyName =
            Policy == EModuleLifetimePolicy::Resident ? "Resident (release failed)" :
            Policy == EModuleLifetimePolicy::Unknown ? "Unknown" :
            "NonResident";
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Package '{}' for module '{}' survived object runtime shutdown "
            "(policy: {}, package ID: {}, {} child object(s)).",
            Package ? Package->GetPackagePath().CStr() : "<null>",
            Pair.first.CStr(),
            PolicyName,
            Package ? Package->GetUniqueID() : 0,
            Package ? Package->GetChildren().Num() : 0
        );
    }
    for (const auto& Pair : ContentPackagesByPath)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Content package '{}' survived object runtime shutdown.",
            Pair.first.CStr());
    }
    ContentPackagesByPath.Empty();
    ModulePackages.Empty();
    PackagesByPath.Empty();

    AuditLiveObjects("engine shutdown");

    // Class default objects are metadata, not gameplay objects. Destroy them last, repeatedly,
    // because destroying one converts its default subobjects into ordinary instances.
    bool bDestroyedAny = true;
    while (bDestroyedAny)
    {
        bDestroyedAny = false;
        for (auto& Pair : Classes)
        {
            if (Pair.second.ClassDefaultObject)
            {
                DestroyClassDefaultObject(Pair.second);
                bDestroyedAny = true;
                break;
            }
        }
    }
}

bool FObjectRegistry::RegisterModulePackage(
    const FString& ModuleName,
    const FString& PackagePath)
{
    CheckGameThread("RegisterModulePackage");

    if (ModuleName.IsEmpty() || PackagePath.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Cannot register an empty module name or package path.");
        return false;
    }

    if (FModuleManager::Get().IsModuleUnloading(ModuleName))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Refused to register a package for '{}' during module teardown.",
            ModuleName.CStr());
        return false;
    }

    if (RPackage** Existing = ModulePackages.Find(ModuleName))
    {
        if (*Existing && (*Existing)->GetPackagePath() == PackagePath)
        {
            return true;
        }

        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Module '{}' already has a different package registered.",
            ModuleName.CStr());
        return false;
    }

    if (!FReflectionRegistry::Get().RegisterModulePackage(ModuleName, PackagePath))
    {
        return false;
    }

    EnsureBootstrapClasses();

    FClassInfo* PackageClass = Classes.Find(RPackage::StaticClassName());
    RPackage* Package = PackageClass
        ? static_cast<RPackage*>(ConstructInternal(PackageClass, nullptr))
        : nullptr;
    if (!Package)
    {
        FReflectionRegistry::Get().UnregisterModulePackages(ModuleName);
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Failed to create package '{}' for module '{}'.",
            PackagePath.CStr(), ModuleName.CStr());
        return false;
    }

    Package->SetPackagePath(PackagePath);
    ModulePackages.Add(ModuleName, Package);
    PackagesByPath.Add(PackagePath, Package);
    TELOS_LOG(LogCore, Info,
        "[ObjectRegistry] Registered package '{}' for module '{}'.",
        PackagePath.CStr(), ModuleName.CStr());
    return true;
}

RObject* FObjectRegistry::GetModulePackage(const FString& ModuleName) const
{
    CheckGameThread("GetModulePackage");
    RPackage* const* Package = ModulePackages.Find(ModuleName);
    if (Package)
    {
        return *Package;
    }

    // The object runtime itself uses the intrinsic RObject package. Its
    // implementation module has no separate package contribution.
    if (ModuleName == TELOS_CURRENT_MODULE_NAME)
    {
        Package = ModulePackages.Find(FString(BootstrapModuleName));
        return Package ? *Package : nullptr;
    }

    return nullptr;
}

RPackage* FObjectRegistry::FindPackageByPath(const FString& PackagePath) const
{
    CheckGameThread("FindPackageByPath");
    RPackage* const* Package = PackagesByPath.Find(PackagePath);
    return Package ? *Package : nullptr;
}

RPackage* FObjectRegistry::CreateContentPackage(const FString& PackagePath)
{
    CheckGameThread("CreateContentPackage");

    if (bShutdownExecuted || PackagePath.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Refused to create a content package with an empty path or during shutdown.");
        return nullptr;
    }

    if (PackagesByPath.Contains(PackagePath))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] A package is already registered at '{}'.",
            PackagePath.CStr());
        return nullptr;
    }

    EnsureBootstrapClasses();

    FClassInfo* PackageClass = Classes.Find(RPackage::StaticClassName());
    RPackage* Package = PackageClass
        ? static_cast<RPackage*>(ConstructInternal(PackageClass, nullptr))
        : nullptr;
    if (!Package)
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectRegistry] Failed to create content package '{}'.",
            PackagePath.CStr());
        return nullptr;
    }

    Package->SetPackagePath(PackagePath);
    ContentPackagesByPath.Add(PackagePath, Package);
    PackagesByPath.Add(PackagePath, Package);

    TELOS_LOG(LogCore, Info,
        "[ObjectRegistry] Created content package '{}'.",
        PackagePath.CStr());
    return Package;
}

bool FObjectRegistry::DestroyContentPackage(RPackage* Package)
{
    CheckGameThread("DestroyContentPackage");

    // Validate the pointer against the live registry before dereferencing it.
    if (!Package || !IsRegisteredInstance(Package))
        return false;

    const FString PackagePath = Package->GetPackagePath();
    RPackage* const* OwnedPackage = ContentPackagesByPath.Find(PackagePath);
    if (!OwnedPackage || *OwnedPackage != Package)
    {
        TELOS_LOG(LogCore, Warning,
            "[ObjectRegistry] Refused to destroy '{}': it is not an independently-owned content package.",
            PackagePath.CStr());
        return false;
    }

    int32_t PinnedObjects = 0;
    if (!CanDestroyObjectTree(Package, &PinnedObjects))
    {
        TELOS_LOG(LogCore, Warning,
            "[ObjectRegistry] Refused to destroy content package '{}': {} object(s) in its owned tree are pinned.",
            PackagePath.CStr(), PinnedObjects);
        return false;
    }

    // Remove lookup entries before destroying children so reentrant asset lookups
    // cannot rediscover a package whose hierarchy is being torn down.
    ContentPackagesByPath.Remove(PackagePath);
    PackagesByPath.Remove(PackagePath);
    DestroyObject(Package);
    return true;
}

bool FObjectRegistry::ReleaseModuleObjects(const FString& ModuleName)
{
    CheckGameThread("ReleaseModuleObjects");

    RPackage* const* Found = ModulePackages.Find(ModuleName);
    RPackage* Package = Found ? *Found : nullptr;

    int32_t PinnedObjects = 0;
    if (Package && !CanDestroyObjectTree(Package, &PinnedObjects))
    {
        TELOS_LOG(LogCore, Warning,
            "[ObjectRegistry] Cannot release module '{}': {} object(s) in its package tree are pinned.",
            ModuleName.CStr(), PinnedObjects);
        return false;
    }

    // Visit live instances once rather than scanning the full instance registry once
    // for every class owned by this module. Package ownership and foreign CDO
    // subobject rules remain exactly the same as the previous preflight.
    for (const auto& InstancePair : LiveInstances)
    {
        const FLiveInstanceRecord& Record = InstancePair.second;
        const FClassInfo* ClassInfo = Record.ClassInfo;
        if (!ClassInfo || ClassInfo->GetOwningModule() != ModuleName
            || Record.Kind == EInstanceKind::ClassDefaultObject)
        {
            continue;
        }

        if (Record.SharedReferenceCount > 0)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ObjectRegistry] Cannot release module '{}': object '{}' (ID: {}) still has {} shared reference(s).",
                ModuleName.CStr(),
                ClassInfo->GetName().CStr(),
                Record.Instance ? Record.Instance->GetUniqueID() : InstancePair.first,
                Record.SharedReferenceCount
            );
            return false;
        }

        if (Record.Kind == EInstanceKind::DefaultSubobject)
        {
            if (Record.OwnerClass && Record.OwnerClass->GetOwningModule() == ModuleName)
                continue;
        }
        else if (Package && Record.Instance && IsOwnedBy(Record.Instance, Package))
        {
            continue;
        }

        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Cannot release objects for '{}': instance of '{}' (ID: {}) "
            "is not owned by that module's package. The module must remain loaded.",
            ModuleName.CStr(),
            ClassInfo->GetName().CStr(),
            Record.Instance ? Record.Instance->GetUniqueID() : InstancePair.first
        );
        return false;
    }

    // No externally-owned instances remain. Remove the lookup before destroying
    // the package so reentrant lookups cannot return a dying root.
    ModulePackages.Remove(ModuleName);
    if (Package)
    {
        PackagesByPath.Remove(Package->GetPackagePath());
        DestroyObject(Package);
    }

    int32_t LiveCount = 0;
    if (HasLiveInstancesForModule(ModuleName, &LiveCount))
    {
        // This is now an invariant failure rather than an expected unload refusal.
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] '{}' still has {} live object(s) after its package was released. "
            "The object registry's ownership accounting is inconsistent.",
            ModuleName.CStr(),
            LiveCount
        );
        return false;
    }

    return true;
}


int32_t FObjectRegistry::AuditLiveObjects(const char* Phase) const
{
    CheckGameThread("AuditLiveObjects");

    int32_t Survivors = 0;
    for (const auto& Pair : LiveInstances)
    {
        const FLiveInstanceRecord& Record = Pair.second;

        // Class default objects are metadata, and default subobjects are owned by one.
        if (Record.Kind != EInstanceKind::Ordinary)
        {
            continue;
        }

        const RObject* Outer = Record.Instance->GetOuter();
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] Leaked object at {}: '{}' (ID: {}, outer: '{}/{}'). Nothing owns it, so it lives until process exit.",
            Phase,
            Record.ClassInfo ? Record.ClassInfo->GetName().CStr() : "<unknown>",
            Pair.first,
            Outer ? Outer->GetClassName() : "None",
            Outer ? Outer->GetUniqueID() : 0
        );
        ++Survivors;
    }

    if (Survivors != 0)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRegistry] {} object(s) leaked at {}. Objects that cross a module boundary need a TWeakObjectPtr, not a raw pointer.",
            Survivors,
            Phase
        );
    }
    return Survivors;
}

// Only the registry may delete an RObject: operator delete is protected and Destroy() is the
// public path. Class default objects are owned by the registry and cannot be destroyed here.
bool FObjectRegistry::BeginObjectGraphLoad(TArray<uint64_t>& CreatedInstanceIDs)
{
    CheckGameThread("BeginObjectGraphLoad");
    if (ActiveGraphLoadInstances)
        return false;
    CreatedInstanceIDs.Empty();
    ActiveGraphLoadInstances = &CreatedInstanceIDs;
    return true;
}

void FObjectRegistry::CommitObjectGraphLoad(TArray<uint64_t>& CreatedInstanceIDs)
{
    CheckGameThread("CommitObjectGraphLoad");
    if (ActiveGraphLoadInstances == &CreatedInstanceIDs)
        ActiveGraphLoadInstances = nullptr;
}

bool FObjectRegistry::RollbackObjectGraphLoad(TArray<uint64_t>& CreatedInstanceIDs)
{
    CheckGameThread("RollbackObjectGraphLoad");
    if (ActiveGraphLoadInstances == &CreatedInstanceIDs)
        ActiveGraphLoadInstances = nullptr;

    // A constructor or load callback may have published a strong handle outside the
    // transaction. Never force-delete an object behind that handle. Preflight every
    // created tree before mutating anything so rollback is all-or-nothing.
    for (uint64_t ID : CreatedInstanceIDs)
    {
        RObject* Instance = FindSharedInstance(ID);
        if (Instance && !CanDestroyObjectTree(Instance))
        {
            TELOS_LOG(LogCore, Error,
                "[ObjectRegistry] Object-graph rollback is blocked by an escaped strong object handle; created objects remain registered.");
            return false;
        }
    }

    for (int32_t Index = CreatedInstanceIDs.Num() - 1; Index >= 0; --Index)
    {
        RObject* Instance = FindSharedInstance(CreatedInstanceIDs[Index]);
        if (Instance)
            DestroyObject(Instance);
    }
    CreatedInstanceIDs.Empty();
    return true;
}

void FObjectRegistry::DestroyObject(RObject* Obj)
{
    (void)DestroyObjectTree(Obj);
}

bool FObjectRegistry::DestroyObjectTree(RObject* Obj)
{
    return DestroyObjectTreeInternal(Obj, false);
}

bool FObjectRegistry::DestroyObjectTreeInternal(
    RObject* Obj,
    bool bAllowAlreadyDestroying)
{
    if (!Obj)
        return true;

    CheckGameThread("Destroy");
    const uint64_t UniqueID = FindUniqueID(Obj);
    if (UniqueID == 0)
        return false;

    if (IsClassDefaultObject(UniqueID))
    {
        TELOS_LOG(LogCore, Error,
            "[RObject] Refusing to Destroy() the class default object of '{}'. It is owned by the registry.",
            Obj->GetClassName());
        return false;
    }

    FLiveInstanceRecord* RootRecord = LiveInstances.Find(UniqueID);
    if (!RootRecord || RootRecord->Instance != Obj)
        return false;

    if (RootRecord->bIsTemplateObject)
    {
        TELOS_LOG(LogCore, Error,
            "[RObject] Refusing to destroy template default subobject '{}'.",
            Obj->GetDefaultSubobjectName().CStr());
        return false;
    }

    if (RootRecord->bIsBeingDestroyed && !bAllowAlreadyDestroying)
    {
        TELOS_LOG(LogCore, Warning,
            "[RObject] Ignored re-entrant Destroy() for '{}' (ID {}): its ownership tree is already being destroyed.",
            Obj->GetClassName(), UniqueID);
        return false;
    }

    int32_t PinnedObjects = 0;
    if (!CanDestroyObjectTree(Obj, &PinnedObjects))
    {
        TELOS_LOG(LogCore, Warning,
            "[RObject] Refused to destroy '{}' (ID {}): {} object(s) in its owned tree are pinned. Release those handles and retry.",
            Obj->GetClassName(), UniqueID, PinnedObjects);
        return false;
    }

    // Freeze the full ownership tree before calling user callbacks. This prevents
    // BeginDestroy from acquiring new strong handles or changing the tree after the
    // pin preflight has succeeded.
    TArray<RObject*> Pending;
    TSet<RObject*> Visited;
    Pending.Add(Obj);
    while (!Pending.IsEmpty())
    {
        RObject* Current = Pending[Pending.Num() - 1];
        Pending.RemoveAtSwap(Pending.Num() - 1);
        if (!Current || !Visited.Add(Current))
            continue;

        const uint64_t CurrentID = FindUniqueID(Current);
        FLiveInstanceRecord* CurrentRecord =
            CurrentID ? LiveInstances.Find(CurrentID) : nullptr;
        if (!CurrentRecord || CurrentRecord->Instance != Current)
        {
            TELOS_LOG(LogCore, Fatal,
                "[ObjectRegistry] Ownership tree became invalid after destruction preflight.");
            return false;
        }

        CurrentRecord->bIsBeingDestroyed = true;
        for (RObject* Child : Current->GetChildren())
            if (Child)
                Pending.Add(Child);
    }

    Obj->BeginDestroy();
    delete Obj;
    return true;
}

// ==============================================================================
// RObject Ownership Tree Implementation
// ==============================================================================

RObject::RObject(RObject* InOuter)
{
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("RObject::RObject");

    UniqueID = AllocateUniqueID();
    Registry.RegisterInstance(UniqueID, this);   // also assigns ClassInfo

    if (InOuter)
    {
        SetOuter(InOuter);
    }
}

RObject::~RObject()
{
    FObjectRegistry::Get().CheckGameThread("~RObject");

    FObjectRegistry::Get().UnregisterInstance(UniqueID);

    DestroyChildren();

    if (Outer)
    {
        Outer->RemoveChild(this);
        Outer = nullptr;
    }
}

void RObject::SetOuter(RObject* InOuter)
{
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("SetOuter");

    // Validate this object by address before using registry metadata.
    if (!Registry.IsRegisteredInstance(this))
    {
        TELOS_LOG(LogCore, Error,
            "[RObject] Rejected SetOuter() for an unregistered object.");
        return;
    }
    const uint64_t ThisID = Registry.FindUniqueID(this);
    const FObjectRegistry::FLiveInstanceRecord* ThisRecord =
        Registry.LiveInstances.Find(ThisID);
    if (!ThisRecord || ThisRecord->bIsBeingDestroyed)
    {
        TELOS_LOG(LogCore, Warning,
            "[RObject] Rejected SetOuter() for '{}' (ID {}): its ownership tree is being destroyed.",
            GetClassName(), ThisID);
        return;
    }
    // Template objects have a fixed ownership path. Moving one would invalidate its
    // owner-local name and the matching CDO template relationship. The registry does not
    // detach templates through DestroyObject; CDO teardown destroys them with their owner.
    if ((bIsTemplateObject &&
         (Registry.IsClassDefaultObject(UniqueID) || (Outer && Outer != InOuter))) ||
        (!DefaultSubobjectName.IsEmpty() && Outer && Outer != InOuter))
    {
        TELOS_LOG(LogCore, Error,
            "[RObject] Rejected SetOuter() on object with immutable default-subobject identity '{}'.",
            DefaultSubobjectName.IsEmpty() ? GetClassName() : DefaultSubobjectName.CStr());
        return;
    }

    // An Outer is a lifetime owner. Reparenting transfers ownership explicitly, and the new
    // owner must remain registered for the full duration of the transfer.
    if (InOuter && !Registry.IsRegisteredInstance(InOuter))
    {
        TELOS_LOG(LogCore, Error,
            "[RObject] Rejected SetOuter() to an unregistered outer.");
        return;
    }
    if (InOuter)
    {
        const uint64_t OuterID = Registry.FindUniqueID(InOuter);
        const FObjectRegistry::FLiveInstanceRecord* OuterRecord =
            Registry.LiveInstances.Find(OuterID);
        if (!OuterRecord || OuterRecord->bIsBeingDestroyed)
        {
            TELOS_LOG(LogCore, Warning,
                "[RObject] Rejected SetOuter() to '{}': its ownership tree is being destroyed.",
                InOuter->GetClassName());
            return;
        }
    }

    // Packages are permanent hierarchy roots. They may own objects, but can never
    // themselves be attached beneath another object.
    if (IsA<RPackage>() && InOuter != nullptr)
    {
        TELOS_LOG(LogCore, Error,
            "[RObject] Rejected SetOuter() on package '{}': package outers must remain null.",
            GetClassName());
        return;
    }

    if (Outer == InOuter)
    {
        return;
    }

    std::unordered_set<const RObject*> SeenAncestors;
    for (const RObject* Ancestor = InOuter; Ancestor != nullptr;)
    {
        if (!Registry.IsRegisteredInstance(Ancestor) ||
            !SeenAncestors.insert(Ancestor).second)
        {
            TELOS_LOG(LogCore, Warning,
                "[RObject] Rejected SetOuter() on '{}' (ID: {}): the requested Outer chain contains an unregistered object or cycle.",
                GetClassName(), UniqueID);
            return;
        }
        if (Ancestor == this)
        {
            TELOS_LOG(LogCore, Warning,
                "[RObject] Rejected cyclic SetOuter() on '{}' (ID: {}).",
                GetClassName(), UniqueID);
            return;
        }
        Ancestor = Ancestor->GetOuter();
    }

    // Snapshot descendant identities before changing the Outer chain. A plain RObject
    // intermediary may own WObjects, so every descendant must be allowed to follow it.
    TArray<uint64_t> DescendantIDs;
    std::unordered_set<uint64_t> SeenDescendants;
    for (int32_t Index = 0; Index < OwnedChildren.Num(); ++Index)
    {
        RObject* Child = OwnedChildren[Index];
        if (Child && Registry.IsRegisteredInstance(Child) && Child->GetOuter() == this)
        {
            const uint64_t ChildID = Child->GetUniqueID();
            if (SeenDescendants.insert(ChildID).second)
                DescendantIDs.Add(ChildID);
        }
    }

    for (int32_t Index = 0; Index < DescendantIDs.Num(); ++Index)
    {
        RObject* Descendant = Registry.FindInstance(DescendantIDs[Index]);
        if (!Descendant)
            continue;

        for (RObject* Child : Descendant->GetChildren())
        {
            if (!Child || !Registry.IsRegisteredInstance(Child) ||
                Child->GetOuter() != Descendant)
                continue;
            const uint64_t ChildID = Child->GetUniqueID();
            if (SeenDescendants.insert(ChildID).second)
                DescendantIDs.Add(ChildID);
        }
    }

    if (!CanChangeOuterHierarchy(this, Outer, InOuter))
    {
        TELOS_LOG(LogCore, Warning,
            "[RObject] Rejected SetOuter() on '{}' (ID {}): the object vetoed this ownership change.",
            GetClassName(), ThisID);
        return;
    }

    for (uint64_t DescendantID : DescendantIDs)
    {
        RObject* Descendant = Registry.FindInstance(DescendantID);
        if (Descendant && !Descendant->CanChangeOuterHierarchy(this, Outer, InOuter))
        {
            TELOS_LOG(LogCore, Warning,
                "[RObject] Rejected SetOuter() on '{}' (ID {}): descendant '{}' (ID {}) vetoed this ownership change.",
                GetClassName(), ThisID, Descendant->GetClassName(), DescendantID);
            return;
        }
    }

    RObject* PreviousOuter = Outer;
    if (Outer)
    {
        Outer->RemoveChild(this);
    }
    Outer = InOuter;
    if (Outer)
    {
        Outer->AddChild(this);
    }

    // CDO templates and live default-subobject trees are assembled in several nested
    // constructor calls. Do not expose intermediate ownership changes; the completed live
    // hierarchy replays one notification per object after template defaults are applied.
    const bool bDeferOuterChanged =
        Registry.ActiveCdoContext != nullptr ||
        Registry.ActiveInstancingContext != nullptr ||
        Registry.ActiveConstructorDepth > 0;
    if (!bDeferOuterChanged)
    {
        // The descendant list was preflighted before mutation. Notify the moved object
        // first; callbacks may still mutate the tree, so descendants are revalidated below.
        OnOuterChanged(PreviousOuter, InOuter);
        OnOuterHierarchyChanged(this, PreviousOuter, InOuter);

        for (uint64_t DescendantID : DescendantIDs)
        {
            RObject* Descendant = Registry.FindInstance(DescendantID);
            if (!Descendant)
                continue;

            bool bStillDescendant = false;
            for (RObject* Ancestor = Descendant->GetOuter();
                 Ancestor;
                 Ancestor = Ancestor->GetOuter())
            {
                if (Ancestor == this)
                {
                    bStillDescendant = true;
                    break;
                }
            }

            // Earlier lifecycle callbacks may have reparented or destroyed this
            // object. Only propagate the hierarchy change through the subtree that
            // still belongs to the moved ancestor.
            if (bStillDescendant)
                Descendant->OnOuterHierarchyChanged(this, PreviousOuter, InOuter);
        }
    }
}

RObject* RObject::FindDefaultSubobject(const FString& Name) const
{
    if (Name.IsEmpty())
        return nullptr;
    for (RObject* Child : OwnedChildren)
        if (Child && Child->DefaultSubobjectName == Name)
            return Child;
    return nullptr;
}

void RObject::AddChild(RObject* Child)
{
    if (Child)
    {
        OwnedChildren.Add(Child);
    }
}

void RObject::RemoveChild(RObject* Child)
{
    if (!Child)
    {
        return;
    }

    // Search from the back on purpose. DestroyChildren() always deletes the last child, and
    // ~RObject() calls RemoveChild() on itself while it is still the last element, so the common
    // teardown path finds its entry on the first comparison. A front-to-back scan made destroying
    // N children O(N^2). Removing from the middle shifts only the tail and keeps the surviving
    // siblings in order, so destruction order stays deterministic.
    for (int32_t Index = OwnedChildren.Num() - 1; Index >= 0; --Index)
    {
        if (OwnedChildren[Index] == Child)
        {
            OwnedChildren.RemoveAt(Index);
            return;
        }
    }
}

void RObject::DestroyChildren()
{
    while (!OwnedChildren.IsEmpty())
    {
        const int32_t PreviousChildCount = OwnedChildren.Num();
        RObject* Child = OwnedChildren[PreviousChildCount - 1];
        FObjectRegistry& Registry = FObjectRegistry::Get();
        if (Child && Child->IsTemplateObject())
            Registry.DestroyTemplateSubobject(Child);
        else if (Child)
            Registry.DestroyObjectTreeInternal(Child, true);

        if (OwnedChildren.Num() >= PreviousChildCount)
        {
            TELOS_LOG(LogCore, Fatal,
                "[RObject] Failed to destroy an owned child of '{}'. Refusing to continue with a dangling Outer relationship.",
                GetClassName());
            return;
        }
    }
}

