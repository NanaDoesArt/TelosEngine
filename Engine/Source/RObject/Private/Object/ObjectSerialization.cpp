#include "Object/ObjectSerialization.h"
#include "Core.h"
#include "Serialization.h"

namespace
{
    // RObject owns the identity policy and wire representation. Generic Serialization
    // only asks the archive consumer to serialize an opaque reference slot.
    bool SerializePersistentObjectReference(FArchive& Ar, void*& Reference, void*)
    {
        FString PersistentID;
        if (Ar.IsSaving())
        {
            RObject* Object = static_cast<RObject*>(Reference);
            if (Object)
            {
                PersistentID = Object->GetPersistentID();
                if (PersistentID.IsEmpty())
                {
                    Ar.SetError();
                    return false;
                }
            }
        }

        Ar << PersistentID;
        if (Ar.IsError())
            return false;

        if (Ar.IsLoading())
        {
            Reference = PersistentID.IsEmpty()
                ? nullptr
                : static_cast<void*>(FObjectRegistry::Get().FindObjectByPersistentID(PersistentID));
            if (!PersistentID.IsEmpty() && !Reference)
            {
                // Individual records still require an already-registered target.
                // The graph operation will replace this policy with its load context.
                Ar.SetError();
                return false;
            }
        }
        return !Ar.IsError();
    }

    class FScopedObjectReferenceSerializer
    {
    public:
        explicit FScopedObjectReferenceSerializer(FArchive& InArchive)
            : Archive(InArchive),
              PreviousSerializer(InArchive.GetReferenceSerializer()),
              PreviousContext(InArchive.GetReferenceSerializerContext())
        {
            Archive.SetReferenceSerializer(&SerializePersistentObjectReference, nullptr);
        }

        ~FScopedObjectReferenceSerializer()
        {
            Archive.SetReferenceSerializer(PreviousSerializer, PreviousContext);
        }

        FScopedObjectReferenceSerializer(const FScopedObjectReferenceSerializer&) = delete;
        FScopedObjectReferenceSerializer& operator=(const FScopedObjectReferenceSerializer&) = delete;

    private:
        FArchive& Archive;
        FArchive::FReferenceSerializer PreviousSerializer;
        void* PreviousContext;
    };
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
    if (Version >= 2u)
        Ar << PersistentID;
    if (Ar.IsError())
    {
        return false;
    }

    FScopedObjectReferenceSerializer ReferenceSerializer(Ar);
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
    if (Ar.IsError())
        return false;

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

    // Version 1 predates persistent identities and remains readable for migration.
    // The object constructor assigns it a fresh identity. Version 2 stores stable IDs.
    if (Version == 0u || Version > ObjectRecordVersion)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectSerialization] Unsupported object record version {} (supported: 1-{}).",
            Version,
            ObjectRecordVersion
        );
        Ar.SetError();
        return false;
    }

    Ar << ClassPath;
    if (!Ar.IsError() && Version >= 2u)
        Ar << PersistentID;
    if (Ar.IsError())
        return false;

    if (ClassPath.IsEmpty() || (Version >= 2u && PersistentID.IsEmpty()))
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

    if (Version >= 2u && !Registry.RestorePersistentID(Object, PersistentID))
    {
        TELOS_LOG(LogCore, Error,
            "[ObjectSerialization] Could not restore persistent identity '{}' for '{}'; it may already be in use.",
            PersistentID.CStr(), ClassPath.CStr());
        Destroy(Object);
        Ar.SetError();
        return false;
    }

    FScopedObjectReferenceSerializer ReferenceSerializer(Ar);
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
