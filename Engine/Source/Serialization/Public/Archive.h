#pragma once

#include "SerializationAPI.h"
#include "Containers/String.h"
#include <cstddef>
#include <cstdint>

enum class EArchiveMode : uint8_t
{
    Saving,
    Loading
};

// The operation being performed with this archive controls property filtering.
// Persistent data excludes Transient properties; duplication preserves them but
// excludes DuplicateTransient properties.
enum class EArchivePurpose : uint8_t
{
    Persistent,
    Duplicate
};

class FScopedReferenceSerializer;

// A format-independent stream of serialized bytes.
// Archives transport values; callers decide which values belong in a record.
class Serialization_API FArchive
{
public:
    virtual ~FArchive() = default;

    virtual EArchiveMode GetMode() const = 0;
    virtual void SerializeBytes(void* Data, uint64_t Size) = 0;

    bool IsSaving() const { return GetMode() == EArchiveMode::Saving; }
    bool IsLoading() const { return GetMode() == EArchiveMode::Loading; }
    bool IsError() const { return bError; }

    EArchivePurpose GetPurpose() const { return Purpose; }
    void SetPurpose(EArchivePurpose InPurpose) { Purpose = InPurpose; }

    void SetError() { bError = true; }

    // Generic, type-erased reference serialization hook. The archive and Serialization
    // modules do not assign meaning to a reference; a consumer such as RObject supplies
    // the policy and wire representation.
    using FReferenceSerializer = bool (*)(FArchive&, void*&, void*);
    bool SerializeReference(void*& Reference)
    {
        if (IsError())
            return false;
        if (!ReferenceSerializer)
        {
            SetError();
            return false;
        }
        if (!ReferenceSerializer(*this, Reference, ReferenceSerializerContext))
        {
            SetError();
            return false;
        }
        return !IsError();
    }
    uint64_t GetMaxStringBytes() const { return MaxStringBytes; }
    void SetMaxStringBytes(uint64_t MaxBytes) { MaxStringBytes = MaxBytes; }

    uint64_t GetMaxContainerElements() const { return MaxContainerElements; }
    void SetMaxContainerElements(uint64_t MaxElements) { MaxContainerElements = MaxElements; }

    // Propagate archive policy and reference resolution into a bounded field substream.
    void CopySettingsTo(FArchive& Other) const
    {
        Other.Purpose = Purpose;
        Other.MaxStringBytes = MaxStringBytes;
        Other.MaxContainerElements = MaxContainerElements;
        Other.ReferenceSerializer = ReferenceSerializer;
        Other.ReferenceSerializerContext = ReferenceSerializerContext;
    }

    // FString is encoded as a uint32 byte count followed by UTF-8 bytes without a
    // terminator. The archive does not validate or normalize UTF-8.
    void SerializeString(FString& Value);

protected:
    bool bError = false;
    EArchivePurpose Purpose = EArchivePurpose::Persistent;
    uint64_t MaxStringBytes = 64ull * 1024ull * 1024ull;
    uint64_t MaxContainerElements = 1ull * 1024ull * 1024ull;
    FReferenceSerializer ReferenceSerializer = nullptr;
    void* ReferenceSerializerContext = nullptr;

private:
    friend class FScopedReferenceSerializer;
    void SetReferenceSerializer(FReferenceSerializer Serializer, void* Context)
    {
        ReferenceSerializer = Serializer;
        ReferenceSerializerContext = Context;
    }
    FReferenceSerializer GetReferenceSerializer() const { return ReferenceSerializer; }
    void* GetReferenceSerializerContext() const { return ReferenceSerializerContext; }
};

// Temporarily changes an archive's property-filtering purpose and restores the
// previous purpose on every exit path.
class Serialization_API FScopedArchivePurpose
{
public:
    FScopedArchivePurpose(FArchive& InArchive, EArchivePurpose InPurpose)
        : Archive(InArchive), PreviousPurpose(InArchive.GetPurpose())
    {
        Archive.SetPurpose(InPurpose);
    }

    ~FScopedArchivePurpose()
    {
        Archive.SetPurpose(PreviousPurpose);
    }

    FScopedArchivePurpose(const FScopedArchivePurpose&) = delete;
    FScopedArchivePurpose& operator=(const FScopedArchivePurpose&) = delete;

private:
    FArchive& Archive;
    EArchivePurpose PreviousPurpose;
};

// Temporarily installs a reference policy on an archive and restores the previous
// callback and context even when serialization exits early or throws.
class Serialization_API FScopedReferenceSerializer
{
public:
    FScopedReferenceSerializer(
        FArchive& InArchive,
        FArchive::FReferenceSerializer Serializer,
        void* Context = nullptr)
        : Archive(InArchive),
          PreviousSerializer(InArchive.GetReferenceSerializer()),
          PreviousContext(InArchive.GetReferenceSerializerContext())
    {
        Archive.SetReferenceSerializer(Serializer, Context);
    }

    ~FScopedReferenceSerializer()
    {
        Archive.SetReferenceSerializer(PreviousSerializer, PreviousContext);
    }

    FScopedReferenceSerializer(const FScopedReferenceSerializer&) = delete;
    FScopedReferenceSerializer& operator=(const FScopedReferenceSerializer&) = delete;

private:
    FArchive& Archive;
    FArchive::FReferenceSerializer PreviousSerializer;
    void* PreviousContext;
};
