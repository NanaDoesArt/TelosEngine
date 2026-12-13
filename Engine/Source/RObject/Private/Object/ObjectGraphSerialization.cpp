#include "Object/ObjectSerialization.h"
#include "Object/ObjectVisitation.h"
#include "Core.h"
#include "Serialization.h"

#include <string>
#include <unordered_set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
    constexpr uint32_t ObjectGraphTag = 0x46524754u; // "TGRF"
    constexpr uint32_t ObjectGraphVersion = 2u;

    struct FGraphDiscovery
    {
        std::vector<RObject*> Pending;
        std::vector<RObject*> Objects;
        std::unordered_set<RObject*> Seen;
    };

    void CollectGraphReference(
        RObject* Referenced,
        const FPropertyInfo&,
        void* RawContext)
    {
        auto* Discovery = static_cast<FGraphDiscovery*>(RawContext);
        if (Referenced && Discovery &&
            Discovery->Seen.insert(Referenced).second)
            Discovery->Pending.push_back(Referenced);
    }

    bool DiscoverObjectGraph(RObject* Root, std::vector<RObject*>& OutObjects)
    {
        if (!Root)
            return false;
        FGraphDiscovery Discovery;
        Discovery.Seen.insert(Root);
        Discovery.Pending.push_back(Root);
        try
        {
            for (size_t Index = 0; Index < Discovery.Pending.size(); ++Index)
            {
                RObject* Object = Discovery.Pending[Index];
                const FClassInfo* Class = Object ? Object->GetClass() : nullptr;
                if (!Class || !Class->GetTypeInfo())
                {
                    return false;
                }
                Discovery.Objects.push_back(Object);
                ObjectVisitation::VisitEngineReferencesWithContext(
                    *Class->GetTypeInfo(), Object->GetReflectionAddress(),
                    &CollectGraphReference, &Discovery);
            }
        }
        catch (...)
        {
            return false;
        }
        OutObjects = std::move(Discovery.Objects);
        return true;
    }

    bool SerializeGraphReference(FArchive& Ar, void*& Reference, void* Context)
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
        if (Ar.IsLoading() && !PersistentID.IsEmpty())
        {
            RObject* Resolved = nullptr;
            const auto* Objects = static_cast<const std::unordered_map<std::string, RObject*>*>(Context);
            if (Objects)
            {
                const auto Found = Objects->find(PersistentID.CStr());
                if (Found != Objects->end())
                    Resolved = Found->second;
            }
            if (!Resolved)
                Resolved = FObjectRegistry::Get().FindObjectByPersistentID(PersistentID);
            if (!Resolved)
            {
                Ar.SetError();
                return false;
            }
            Reference = static_cast<void*>(Resolved);
        }
        else if (Ar.IsLoading())
            Reference = nullptr;
        return !Ar.IsError();
    }

    class FScopedGraphReferenceSerializer
    {
    public:
        FScopedGraphReferenceSerializer(FArchive& InArchive, void* InContext)
            : Archive(InArchive),
              PreviousSerializer(InArchive.GetReferenceSerializer()),
              PreviousContext(InArchive.GetReferenceSerializerContext())
        {
            Archive.SetReferenceSerializer(&SerializeGraphReference, InContext);
        }
        ~FScopedGraphReferenceSerializer()
        {
            Archive.SetReferenceSerializer(PreviousSerializer, PreviousContext);
        }
        FScopedGraphReferenceSerializer(const FScopedGraphReferenceSerializer&) = delete;
        FScopedGraphReferenceSerializer& operator=(const FScopedGraphReferenceSerializer&) = delete;
    private:
        FArchive& Archive;
        FArchive::FReferenceSerializer PreviousSerializer;
        void* PreviousContext;
    };

    struct FGraphRecord
    {
        uint32_t Version = 0;
        FString ClassPath;
        FString PersistentID;
        FString OuterPersistentID;
        const FClassInfo* Class = nullptr;
        RObject* Object = nullptr;
    };

    bool ReadRecordHeader(FArchive& Ar, FGraphRecord& Record, uint32_t GraphVersion)
    {
        uint32_t Tag = 0;
        Ar << Tag;
        Ar << Record.Version;
        if (Ar.IsError() || Tag != ObjectRecordTag ||
            Record.Version == 0 || Record.Version > ObjectRecordVersion)
        {
            Ar.SetError();
            return false;
        }
        Ar << Record.ClassPath;
        if (Record.Version >= 2)
            Ar << Record.PersistentID;
        if (GraphVersion >= 2)
            Ar << Record.OuterPersistentID;
        if (Ar.IsError() || Record.ClassPath.IsEmpty() ||
            (Record.Version >= 2 && Record.PersistentID.IsEmpty()))
        {
            Ar.SetError();
            return false;
        }
        return true;
    }

    bool WriteRecordHeader(FArchive& Ar, RObject* Object, bool bRoot)
    {
        const FClassInfo* Class = Object ? Object->GetClass() : nullptr;
        if (!Class || Object->GetPersistentID().IsEmpty())
        {
            Ar.SetError();
            return false;
        }
        uint32_t Tag = ObjectRecordTag;
        uint32_t Version = ObjectRecordVersion;
        FString ClassPath = Class->GetPath();
        FString PersistentID = Object->GetPersistentID();
        FString OuterPersistentID;
        if (!bRoot && Object->GetOuter())
        {
            OuterPersistentID = Object->GetOuter()->GetPersistentID();
            if (OuterPersistentID.IsEmpty())
            {
                Ar.SetError();
                return false;
            }
        }
        Ar << Tag;
        Ar << Version;
        Ar << ClassPath;
        Ar << PersistentID;
        Ar << OuterPersistentID;
        return !Ar.IsError();
    }

    bool SerializeGraphPayload(FArchive& Ar, FGraphRecord& Record)
    {
        try
        {
            Record.Object->Serialize(Ar);
        }
        catch (...)
        {
            Ar.SetError();
        }
        return !Ar.IsError();
    }
}

bool SaveObjectGraph(FArchive& Ar, RObject* Root)
{
    if (Ar.IsLoading() || !Root)
    {
        Ar.SetError();
        return false;
    }
    std::vector<RObject*> Objects;
    if (!DiscoverObjectGraph(Root, Objects) || Objects.empty() ||
        Objects.size() > Ar.GetMaxContainerElements() ||
        Objects.size() > static_cast<size_t>(UINT32_MAX))
    {
        Ar.SetError();
        return false;
    }

    uint32_t Tag = ObjectGraphTag;
    uint32_t Version = ObjectGraphVersion;
    uint32_t Count = static_cast<uint32_t>(Objects.size());
    Ar << Tag;
    Ar << Version;
    Ar << Count;
    if (Ar.IsError())
        return false;

    // Store every envelope before any payload. This is what lets the loader
    // construct the complete identity table before the first reference is read.
    for (size_t Index = 0; Index < Objects.size(); ++Index)
        if (!WriteRecordHeader(Ar, Objects[Index], Index == 0))
            return false;

    FScopedGraphReferenceSerializer ReferenceSerializer(Ar, nullptr);
    for (RObject* Object : Objects)
    {
        try
        {
            Object->Serialize(Ar);
        }
        catch (...)
        {
            Ar.SetError();
        }
        if (Ar.IsError())
            return false;
    }
    return !Ar.IsError();
}

bool LoadObjectGraph(
    FArchive& Ar,
    RObject*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass,
    const FClassInfo* RequiredExactClass)
{
    OutRoot = nullptr;
    if (Ar.IsSaving() || !Outer)
    {
        Ar.SetError();
        return false;
    }

    uint32_t Tag = 0, Version = 0, Count = 0;
    Ar << Tag;
    Ar << Version;
    if (Ar.IsError() || Tag != ObjectGraphTag ||
        Version == 0 || Version > ObjectGraphVersion)
    {
        Ar.SetError();
        return false;
    }
    Ar << Count;
    if (Ar.IsError() || Count == 0 ||
        static_cast<uint64_t>(Count) > Ar.GetMaxContainerElements())
    {
        Ar.SetError();
        return false;
    }

    std::vector<FGraphRecord> Records(Count);
    std::unordered_set<std::string> PersistentIDs;
    FObjectRegistry& Registry = FObjectRegistry::Get();

    // Validate all record envelopes and class identities before invoking constructors.
    for (FGraphRecord& Record : Records)
    {
        if (!ReadRecordHeader(Ar, Record, Version))
            return false;
        if (Record.Version >= 2 &&
            !PersistentIDs.insert(Record.PersistentID.CStr()).second)
        {
            Ar.SetError();
            return false;
        }
        Record.Class = Registry.ResolveClass(Record.ClassPath);
        if (!Record.Class)
        {
            Ar.SetError();
            return false;
        }
    }

    if ((RequiredBaseClass && !Registry.IsRegisteredClass(RequiredBaseClass)) ||
        (RequiredExactClass && !Registry.IsRegisteredClass(RequiredExactClass)))
    {
        Ar.SetError();
        return false;
    }
    if (RequiredExactClass && Records.front().Class != RequiredExactClass)
    {
        Ar.SetError();
        return false;
    }
    if (RequiredBaseClass &&
        !Records.front().Class->IsChildOf(RequiredBaseClass))
    {
        Ar.SetError();
        return false;
    }

    const FClassInfo* RootContract =
        RequiredBaseClass ? RequiredBaseClass : Records.front().Class;
    RObject* Root = nullptr;

    // Keep every graph member beneath Root while constructing and deserializing. This
    // provides a rollback owner until payloads and outer identities have been validated.
    for (size_t Index = 0; Index < Records.size(); ++Index)
    {
        FGraphRecord& Record = Records[Index];
        RObject* RecordOuter = Index == 0 ? Outer : Root;
        const FClassInfo* Contract = Index == 0 ? RootContract : Record.Class;
        try
        {
            Record.Object = Registry.ConstructObjectOfClass(
                Record.Class, RecordOuter, Contract);
        }
        catch (...)
        {
            Ar.SetError();
        }
        if (Ar.IsError() || !Record.Object)
        {
            std::vector<RObject*> Created;
            for (const FGraphRecord& CreatedRecord : Records)
                if (CreatedRecord.Object)
                    Created.push_back(CreatedRecord.Object);
            Registry.DestroyObjectGraph(Created.data(), static_cast<uint32_t>(Created.size()));
            return false;
        }
        if (Index == 0)
            Root = Record.Object;
        if (Record.Version >= 2 &&
            !Registry.RestorePersistentID(Record.Object, Record.PersistentID))
        {
            Ar.SetError();
            std::vector<RObject*> Created;
            for (const FGraphRecord& CreatedRecord : Records)
                if (CreatedRecord.Object)
                    Created.push_back(CreatedRecord.Object);
            Registry.DestroyObjectGraph(Created.data(), static_cast<uint32_t>(Created.size()));
            return false;
        }
    }

    std::unordered_map<std::string, RObject*> ObjectsByPersistentID;
    ObjectsByPersistentID.reserve(Records.size());
    for (const FGraphRecord& Record : Records)
        ObjectsByPersistentID.emplace(Record.Object->GetPersistentID().CStr(), Record.Object);

    {
        FScopedGraphReferenceSerializer ReferenceSerializer(Ar, &ObjectsByPersistentID);
        for (FGraphRecord& Record : Records)
            if (!SerializeGraphPayload(Ar, Record))
                break;
    }
    if (Ar.IsError())
    {
        std::vector<RObject*> Created;
        Created.reserve(Records.size());
        for (const FGraphRecord& Record : Records)
            Created.push_back(Record.Object);
        Registry.DestroyObjectGraph(Created.data(), static_cast<uint32_t>(Created.size()));
        return false;
    }

    // Restore non-root Outer relationships after all graph identities exist.
    for (size_t Index = 1; Index < Records.size(); ++Index)
    {
        FGraphRecord& Record = Records[Index];
        if (Version < 2 || Record.OuterPersistentID.IsEmpty())
            continue;

        RObject* ResolvedOuter = nullptr;
        const auto Found = ObjectsByPersistentID.find(Record.OuterPersistentID.CStr());
        if (Found != ObjectsByPersistentID.end())
            ResolvedOuter = Found->second;
        else
            ResolvedOuter = Registry.FindObjectByPersistentID(Record.OuterPersistentID);

        if (!ResolvedOuter)
        {
            Ar.SetError();
            break;
        }
        Record.Object->SetOuter(ResolvedOuter);
        if (Record.Object->GetOuter() != ResolvedOuter)
        {
            Ar.SetError();
            break;
        }
    }

    if (Ar.IsError())
    {
        std::vector<RObject*> Created;
        Created.reserve(Records.size());
        for (const FGraphRecord& Record : Records)
            Created.push_back(Record.Object);
        Registry.DestroyObjectGraph(Created.data(), static_cast<uint32_t>(Created.size()));
        return false;
    }

    OutRoot = Root;
    return true;
}
