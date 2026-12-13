#include "Object/ObjectSerialization.h"
#include "Core.h"
#include "Serialization.h"

namespace
{
    void* ResolvePersistentObjectReference(const FString& PersistentID, void*)
    {
        return FObjectRegistry::Get().FindObjectByPersistentID(PersistentID);
    }
}

bool SaveObject(FArchive& Ar, RObject* Object)
{
    if (Ar.IsLoading())
    {
        TELOS_LOG(LogCore, Error, "[ObjectSerialization] SaveObject() received a loading archive.");
        Ar.SetError();
        return false;
    }

    if (!Object)
    {
        TELOS_LOG(LogCore, Error, "[ObjectSerialization] Refusing to save a null object.");
        Ar.SetError();
        return false;
    }

    const FClassInfo* Class = Object->GetClass();
    if (!Class)
    {
        TELOS_LOG(LogCore, Error, "[ObjectSerialization] Refusing to save an object with no registered class.");
        Ar.SetError();
        return false;
    }

    uint32_t Tag = ObjectRecordTag;
    uint32_t Version = ObjectRecordVersion;
    FString ClassPath = Class->GetPath();
    FString PersistentID = Object->GetPersistentID();
    if (PersistentID.IsEmpty())
    {
        TELOS_LOG(LogCore, Error, "[ObjectSerialization] Refusing to save '{}' without a persistent identity.", ClassPath.CStr());
        Ar.SetError();
        return false;
    }

    Ar << Tag;
    Ar << Version;
    Ar << ClassPath;
    Ar << PersistentID;
    if (Ar.IsError())
    {
        return false;
    }

    try
    {
        Object->Serialize(Ar);
    }
    catch (...)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] '{}' threw while serializing.",
            Class->GetPath().CStr()
        );
        Ar.SetError();
    }

    return !Ar.IsError();
}

bool LoadObject(
    FArchive& Ar,
    RObject*& OutObject,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass,
    const FClassInfo* RequiredExactClass)
{
    OutObject = nullptr;

    if (Ar.IsSaving())
    {
        TELOS_LOG(LogCore, Error, "[ObjectSerialization] LoadObject() received a saving archive.");
        Ar.SetError();
        return false;
    }

    uint32_t Tag = 0;
    uint32_t Version = 0;
    FString ClassPath;
    FString PersistentID;

    Ar << Tag;
    Ar << Version;
    Ar << ClassPath;
    Ar << PersistentID;
    if (Ar.IsError())
    {
        return false;
    }

    if (Tag != ObjectRecordTag)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Object record tag mismatch (found 0x{:08X}, expected 0x{:08X}).",
            Tag,
            ObjectRecordTag
        );
        Ar.SetError();
        return false;
    }

    if (Version != ObjectRecordVersion)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Unsupported object record version {} (expected {}).",
            Version,
            ObjectRecordVersion
        );
        Ar.SetError();
        return false;
    }

    if (ClassPath.IsEmpty() || PersistentID.IsEmpty())
    {
        TELOS_LOG(LogCore, Error, "[ObjectSerialization] Object record has an empty class path or persistent identity.");
        Ar.SetError();
        return false;
    }

    if (!Outer)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Refusing to load '{}' without an outer.",
            ClassPath.CStr()
        );
        Ar.SetError();
        return false;
    }

    FObjectRegistry& Registry = FObjectRegistry::Get();

    // These are non-owning handles supplied by the caller. Validate their identity
    // against registry-owned records before comparing or dereferencing them: a class
    // descriptor may have been invalidated by its module unloading.
    if ((RequiredBaseClass && !Registry.IsRegisteredClass(RequiredBaseClass)) ||
        (RequiredExactClass && !Registry.IsRegisteredClass(RequiredExactClass)))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectSerialization] Refusing to load '{}': a required class handle is stale or unregistered.",
            ClassPath.CStr());
        Ar.SetError();
        return false;
    }

    const FClassInfo* Class = Registry.ResolveClass(ClassPath);
    if (!Class)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Unknown object class '{}'; the class's module may not be loaded.",
            ClassPath.CStr()
        );
        Ar.SetError();
        return false;
    }

    if (RequiredExactClass && Class != RequiredExactClass)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Refusing to load '{}': the configured class is '{}'.",
            ClassPath.CStr(),
            RequiredExactClass->GetPath().CStr()
        );
        Ar.SetError();
        return false;
    }

    if (RequiredBaseClass && !Class->IsChildOf(RequiredBaseClass))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Refusing to load '{}': it does not derive from '{}'.",
            ClassPath.CStr(),
            RequiredBaseClass->GetPath().CStr()
        );
        Ar.SetError();
        return false;
    }

    // ConstructObjectOfClass() requires a base contract. With no caller-supplied base the
    // class is its own contract, which keeps the unrestricted form explicit instead of
    // routing around the typed construction path.
    const FClassInfo* ConstructionContract = RequiredBaseClass ? RequiredBaseClass : Class;

    RObject* Object = nullptr;
    try
    {
        Object = Registry.ConstructObjectOfClass(Class, Outer, ConstructionContract);
    }
    catch (...)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Constructing '{}' threw during load.",
            ClassPath.CStr()
        );
        Ar.SetError();
        return false;
    }

    if (!Object)
    {
        Ar.SetError();
        return false;
    }

    if (!Registry.RestorePersistentID(Object, PersistentID))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectSerialization] Could not restore persistent identity '{}' for '{}'; it may already be in use.",
            PersistentID.CStr(), ClassPath.CStr());
        Destroy(Object);
        Ar.SetError();
        return false;
    }

    Ar.SetObjectReferenceResolver(&ResolvePersistentObjectReference, nullptr);

    try
    {
        Object->Serialize(Ar);
    }
    catch (...)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] '{}' threw while deserializing.",
            ClassPath.CStr()
        );
        Ar.SetError();
    }

    if (Ar.IsError())
    {
        // A partially initialized object is never handed to the caller.
        Destroy(Object);
        return false;
    }

    OutObject = Object;
    return true;
}
