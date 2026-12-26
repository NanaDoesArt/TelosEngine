#pragma once

#include "RObjectAPI.h"
#include "Serialization.h"
#include "Object/Object.h"
#include <cstdint>
#include <type_traits>

// ==============================================================================
 // RObject record envelope
 //
 // An RObject is reconstructed from its concrete class, not from the static type of the
 // pointer that happens to be serialized. The current-build record stores the class path,
 // persistent identity, optional default-subobject name and virtual Serialize() payload.
 // The Outer is supplied by the graph loader before construction.
 // ==============================================================================
 
 // "TOBJ" in little-endian byte order.
 inline constexpr uint32_t ObjectRecordTag = 0x4A424F54u;
 
 // Writes one record for Object. Returns false and marks the archive on a defect.
RObject_API bool SaveObject(FArchive& Ar, RObject* Object);

// Reads one record, resolves and constructs its class, and calls the virtual Serialize().
// Reference identity encoding is installed by this Object-layer operation and scoped to
// the call; generic Serialization only dispatches opaque reference slots to the archive.
// OutObject is set to null on every failure. RequiredBaseClass is checked before
// construction; RequiredExactClass, when non-null, must name the stored class exactly.
RObject_API bool LoadObject(
    FArchive& Ar,
    RObject*& OutObject,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass = nullptr,
    const FClassInfo* RequiredExactClass = nullptr);

// Typed form: T supplies RequiredBaseClass and the returned pointer type. Pass
// RequiredExactClass to enforce a configured class identity.
template <typename T>
bool LoadObject(
    FArchive& Ar,
    T*& OutObject,
    RObject* Outer,
    const FClassInfo* RequiredExactClass = nullptr)
{
    static_assert(std::is_base_of_v<RObject, T>,
        "LoadObject<T>() requires T to derive from RObject.");

    const FClassInfo* RequiredBaseClass =
        FObjectRegistry::Get().FindClass(T::StaticClassName());

    // Never degrade a typed load into an untyped load. The base class must be
    // registered before the stored class identity can be checked safely.
    if (!RequiredBaseClass)
    {
        OutObject = nullptr;
        Ar.SetError();
        return false;
    }

    RObject* Loaded = nullptr;
    if (!LoadObject(Ar, Loaded, Outer, RequiredBaseClass, RequiredExactClass))
    {
        OutObject = nullptr;
        return false;
    }

    OutObject = static_cast<T*>(Loaded);
    return true;
}


// Serializes one typed RObject reference through the archive's active reference
// policy. Object graph save/load installs the persistent-ID resolver on that archive;
// this helper deliberately does not define a separate identity format.
template <typename TObject>
bool SerializeObjectReference(FArchive& Ar, TObject*& Object)
{
    static_assert(std::is_base_of_v<RObject, TObject>,
        "SerializeObjectReference requires an RObject-derived type.");

    void* Reference = nullptr;
    if (Ar.IsSaving() && Object)
        Reference = static_cast<void*>(static_cast<RObject*>(Object));
    if (!Ar.SerializeReference(Reference))
        return false;

    if (Ar.IsLoading())
    {
        RObject* LoadedObject = static_cast<RObject*>(Reference);
        TObject* TypedObject = Cast<TObject>(LoadedObject);
        if (LoadedObject && !TypedObject)
        {
            Ar.SetError();
            return false;
        }
        Object = TypedObject;
    }
    return !Ar.IsError();
}

template <typename TObject>
bool SerializeObjectReferenceArray(FArchive& Ar, TArray<TObject*>& Objects)
{
    static_assert(std::is_base_of_v<RObject, TObject>,
        "SerializeObjectReferenceArray requires an RObject-derived element type.");

    uint32_t Count = 0;
    if (Ar.IsSaving())
    {
        if (static_cast<uint64_t>(Objects.Num()) > Ar.GetMaxContainerElements())
        {
            Ar.SetError();
            return false;
        }
        Count = static_cast<uint32_t>(Objects.Num());
    }

    Ar << Count;
    if (Ar.IsError())
        return false;

    if (Ar.IsLoading())
    {
        if (static_cast<uint64_t>(Count) > Ar.GetMaxContainerElements() ||
            Count > static_cast<uint32_t>(TArray<TObject*>::MaxSize))
        {
            Ar.SetError();
            return false;
        }
        Objects.Empty();
        Objects.Reserve(static_cast<int32_t>(Count));
    }

    for (uint32_t Index = 0; Index < Count; ++Index)
    {
        TObject* Object = Ar.IsSaving()
            ? Objects[static_cast<int32_t>(Index)]
            : nullptr;
        if (!SerializeObjectReference(Ar, Object) || !Object)
        {
            Ar.SetError();
            return false;
        }
        if (Ar.IsLoading())
            Objects.Add(Object);
    }
    return !Ar.IsError();
}

// Object graph operations discover references through RObject reflection. Loading
// registers every member before deserializing any payload, enabling forward and
// cyclic references without retaining pointers into growable containers.
RObject_API bool SaveObjectGraph(FArchive& Ar, RObject* Root);
RObject_API bool LoadObjectGraph(
    FArchive& Ar,
    RObject*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass = nullptr,
    const FClassInfo* RequiredExactClass = nullptr);

// Creates a second instance of an existing graph. Source persistent IDs are used
// only to remap internal references; cloned objects retain their new identities.
//
// The input archive must contain bytes produced by SaveObjectGraph() while its
// purpose was EArchivePurpose::Duplicate. Set that purpose on the saving archive
// before SaveObjectGraph(); this loader scopes Duplicate purpose for the read and
// restores the archive's previous purpose when it returns.
RObject_API bool DuplicateObjectGraph(
    FArchive& Ar,
    RObject*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass = nullptr,
    const FClassInfo* RequiredExactClass = nullptr);

template <typename T>
bool LoadObjectGraph(
    FArchive& Ar,
    T*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredExactClass = nullptr)
{
    static_assert(std::is_base_of_v<RObject, T>,
        "LoadObjectGraph<T>() requires T to derive from RObject.");
    const FClassInfo* RequiredBaseClass =
        FObjectRegistry::Get().FindClass(T::StaticClassName());
    if (!RequiredBaseClass)
    {
        OutRoot = nullptr;
        Ar.SetError();
        return false;
    }
    RObject* Loaded = nullptr;
    if (!LoadObjectGraph(Ar, Loaded, Outer, RequiredBaseClass, RequiredExactClass))
    {
        OutRoot = nullptr;
        return false;
    }
    OutRoot = static_cast<T*>(Loaded);
    return true;
}
