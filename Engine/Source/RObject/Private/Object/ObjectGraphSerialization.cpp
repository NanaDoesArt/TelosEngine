#include "Object/ObjectSerialization.h"
#include "Object/ObjectVisitation.h"
#include "Core.h"
#include "Serialization.h"

#include <algorithm>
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

    bool ShouldSerializeGraphProperty(
        const FPropertyInfo& Property,
        void* RawContext)
    {
        const auto* Archive = static_cast<const FArchive*>(RawContext);
        return Archive && ShouldSerializeReflectedProperty(*Archive, Property);
    }

    bool DiscoverObjectGraph(
        RObject* Root,
        FArchive& Archive,
        std::vector<RObject*>& OutObjects)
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
                // A graph record stores its Outer identity. Include the complete
                // Outer chain so every identity written here can be reconstructed
                // without depending on an unrelated object already being alive.
                if (Object != Root)
                {
                    RObject* Ancestor = Object->GetOuter();
                    while (Ancestor && Ancestor != Root)
                    {
                        if (Discovery.Seen.insert(Ancestor).second)
                            Discovery.Pending.push_back(Ancestor);
                        Ancestor = Ancestor->GetOuter();
                    }
                    if (Ancestor != Root)
                        return false; // The referenced object is outside this graph's ownership tree.
                }

                Discovery.Objects.push_back(Object);
                if (!ObjectVisitation::VisitObjectEngineReferencesWithContext(
                    Object,
                    &CollectGraphReference,
                    &Discovery,
                    &ShouldSerializeGraphProperty,
                    &Archive))
                    return false;

                // Named default subobjects are part of the owner's declared structure, not
                // arbitrary Outer-owned runtime children. Persist them even when no reflected
                // pointer property happens to reference them. Ordinary dynamic children remain
                // graph roots only when reached through reflected references.
                for (RObject* Child : Object->GetChildren())
                {
                    if (Child && Child->IsDefaultSubobject() &&
                        Discovery.Seen.insert(Child).second)
                    {
                        Discovery.Pending.push_back(Child);
                    }
                }
            }
        }
        catch (...)
        {
            return false;
        }
        OutObjects = std::move(Discovery.Objects);
        return true;
    }

    struct FGraphReferenceContext
    {
        const std::unordered_map<std::string, RObject*>* ObjectsByPersistentID = nullptr;
        bool bRequireGraphReferences = false;
    };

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
            const auto* ReferenceContext =
                static_cast<const FGraphReferenceContext*>(Context);
            const auto* Objects = ReferenceContext
                ? ReferenceContext->ObjectsByPersistentID
                : nullptr;
            if (Objects)
            {
                const auto Found = Objects->find(PersistentID.CStr());
                if (Found != Objects->end())
                    Resolved = Found->second;
            }
            // Version-two graphs are self-contained. Falling back to the live
            // registry would make a corrupt/incomplete graph bind to unrelated
            // process state and would bypass the graph's ownership boundary.
            if (!Resolved &&
                !(ReferenceContext && ReferenceContext->bRequireGraphReferences))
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

    struct FGraphRecord
    {
        uint32_t Version = 0;
        FString ClassPath;
        FString PersistentID;
        FString DefaultSubobjectName;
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
        if (Record.Version >= 3)
            Ar << Record.DefaultSubobjectName;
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
        FString DefaultSubobjectName = Object->GetDefaultSubobjectName();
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
        if (bRoot && !DefaultSubobjectName.IsEmpty())
        {
            Ar.SetError();
            return false;
        }
        Ar << ClassPath;
        Ar << PersistentID;
        Ar << DefaultSubobjectName;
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
    if (!DiscoverObjectGraph(Root, Ar, Objects) || Objects.empty() ||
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

    FScopedReferenceSerializer ReferenceSerializer(Ar, &SerializeGraphReference, nullptr);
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

namespace
{
bool LoadObjectGraphInternal(
    FArchive& Ar,
    RObject*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass,
    const FClassInfo* RequiredExactClass,
    bool bGenerateNewIdentities)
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
        Version == 0 || Version > ObjectGraphVersion ||
        (bGenerateNewIdentities && Version < 2u))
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
    if (!Registry.IsRegisteredInstance(Outer) ||
        Outer->IsTemplateObject())
    {
        Ar.SetError();
        return false;
    }

    // Validate all record envelopes and class identities before invoking constructors.
    for (FGraphRecord& Record : Records)
    {
        if (!ReadRecordHeader(Ar, Record, Version))
            return false;
        if (Version >= 2 && Record.Version < 2)
        {
            Ar.SetError();
            return false;
        }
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

    // Version 2 records describe a self-contained ownership tree. Validate
    // that every non-root record's Outer chain reaches the graph root before
    // running any constructors or mutating the object registry. Also derive a
    // parent-before-child construction order so constructors and PostConstruct()
    // observe the correct Outer hierarchy.
    std::unordered_map<std::string, size_t> RecordIndices;
    std::vector<size_t> ConstructionOrder;
    std::vector<size_t> OuterDepths;
    try
    {
        ConstructionOrder.resize(Records.size());
        for (size_t Index = 0; Index < Records.size(); ++Index)
            ConstructionOrder[Index] = Index;

        if (Version >= 2)
        {
            RecordIndices.reserve(Records.size());
            for (size_t Index = 0; Index < Records.size(); ++Index)
                RecordIndices.emplace(Records[Index].PersistentID.CStr(), Index);

            if (!Records.front().OuterPersistentID.IsEmpty())
            {
                Ar.SetError();
                return false;
            }

            OuterDepths.resize(Records.size(), 0);
            const std::string RootID = Records.front().PersistentID.CStr();
            for (size_t Index = 1; Index < Records.size(); ++Index)
            {
                std::string OuterID = Records[Index].OuterPersistentID.CStr();
                bool bReachedRoot = false;
                // A valid chain reaches the root in at most Records.size() hops.
                // The bound also detects cycles without allocating a visited set.
                for (size_t Depth = 1; Depth <= Records.size(); ++Depth)
                {
                    if (OuterID == RootID)
                    {
                        OuterDepths[Index] = Depth;
                        bReachedRoot = true;
                        break;
                    }
                    if (OuterID.empty())
                        break;
                    const auto OuterRecord = RecordIndices.find(OuterID);
                    if (OuterRecord == RecordIndices.end() || OuterRecord->second == 0)
                        break;
                    OuterID = Records[OuterRecord->second].OuterPersistentID.CStr();
                }
                if (!bReachedRoot)
                {
                    Ar.SetError();
                    return false;
                }
            }

            std::stable_sort(ConstructionOrder.begin(), ConstructionOrder.end(),
                [&](size_t Left, size_t Right)
                {
                    return OuterDepths[Left] < OuterDepths[Right];
                });
        }
    }
    catch (...)
    {
        Ar.SetError();
        return false;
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

    TArray<uint64_t> CreatedInstanceIDs;
    if (!Registry.BeginObjectGraphLoad(CreatedInstanceIDs))
    {
        Ar.SetError();
        return false;
    }

    // The registry records every instance created during this scope, including constructor
    // subobjects whose explicit Outer is not one of the serialized graph members. Version-two
    // records are constructed parent-first with their actual Outer already available.
    for (const size_t Index : ConstructionOrder)
    {
        FGraphRecord& Record = Records[Index];
        RObject* RecordOuter = Outer;
        if (Index != 0 && Version >= 2)
        {
            const auto Parent = RecordIndices.find(Record.OuterPersistentID.CStr());
            if (Parent == RecordIndices.end() || !Records[Parent->second].Object)
            {
                Ar.SetError();
                Registry.RollbackObjectGraphLoad(CreatedInstanceIDs);
                return false;
            }
            RecordOuter = Records[Parent->second].Object;
        }
        else if (Index != 0)
        {
            RecordOuter = Root;
        }

        const FClassInfo* Contract = Index == 0 ? RootContract : Record.Class;
        if (Index == 0 && !Record.DefaultSubobjectName.IsEmpty())
        {
            Ar.SetError();
        }
        else if (!Record.DefaultSubobjectName.IsEmpty())
        {
            Record.Object = RecordOuter
                ? RecordOuter->FindDefaultSubobject(Record.DefaultSubobjectName)
                : nullptr;
            if (!Record.Object || Record.Object->GetClass() != Record.Class ||
                Record.Object->GetOuter() != RecordOuter)
                Ar.SetError();
        }
        else
        {
            try
            {
                Record.Object = Registry.ConstructObjectOfClass(
                    Record.Class, RecordOuter, Contract);
            }
            catch (...)
            {
                Ar.SetError();
            }
        }
        if (Ar.IsError() || !Record.Object)
        {
            Registry.RollbackObjectGraphLoad(CreatedInstanceIDs);
            return false;
        }
        if (Index == 0)
            Root = Record.Object;
        if (!bGenerateNewIdentities && Record.Version >= 2 &&
            !Registry.RestorePersistentID(Record.Object, Record.PersistentID))
        {
            Ar.SetError();
            Registry.RollbackObjectGraphLoad(CreatedInstanceIDs);
            return false;
        }
    }

    std::unordered_map<std::string, RObject*> ObjectsByPersistentID;
    try
    {
        ObjectsByPersistentID.reserve(Records.size());
        for (const FGraphRecord& Record : Records)
            ObjectsByPersistentID.emplace(
                (bGenerateNewIdentities
                    ? Record.PersistentID
                    : Record.Object->GetPersistentID()).CStr(),
                Record.Object);
    }
    catch (...)
    {
        Ar.SetError();
        Registry.RollbackObjectGraphLoad(CreatedInstanceIDs);
        return false;
    }

    {
        FGraphReferenceContext ReferenceContext;
        ReferenceContext.ObjectsByPersistentID = &ObjectsByPersistentID;
        ReferenceContext.bRequireGraphReferences = Version >= 2;
        FScopedReferenceSerializer ReferenceSerializer(Ar, &SerializeGraphReference, &ReferenceContext);
        for (FGraphRecord& Record : Records)
            if (!SerializeGraphPayload(Ar, Record))
                break;
    }
    if (Ar.IsError())
    {
        Registry.RollbackObjectGraphLoad(CreatedInstanceIDs);
        return false;
    }

    if (Ar.IsError())
    {
        Registry.RollbackObjectGraphLoad(CreatedInstanceIDs);
        return false;
    }

    Registry.CommitObjectGraphLoad(CreatedInstanceIDs);
    OutRoot = Root;
    return true;
}

}

bool LoadObjectGraph(
    FArchive& Ar,
    RObject*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass,
    const FClassInfo* RequiredExactClass)
{
    return LoadObjectGraphInternal(
        Ar, OutRoot, Outer, RequiredBaseClass, RequiredExactClass, false);
}

bool DuplicateObjectGraph(
    FArchive& Ar,
    RObject*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass,
    const FClassInfo* RequiredExactClass)
{
    Ar.SetPurpose(EArchivePurpose::Duplicate);
    return LoadObjectGraphInternal(
        Ar, OutRoot, Outer, RequiredBaseClass, RequiredExactClass, true);
}
