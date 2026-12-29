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

    struct FGraphDiscovery
    {
        std::vector<RObject*> Pending;
        std::vector<RObject*> Objects;
        std::unordered_set<RObject*> Seen;
        uint64_t MaxObjects = 0;
        bool bValid = true;
    };

    void CollectGraphReference(
        RObject* Referenced,
        const FPropertyInfo&,
        void* RawContext)
    {
        auto* Discovery = static_cast<FGraphDiscovery*>(RawContext);
        if (!Referenced || !Discovery || !Discovery->bValid)
            return;

        // A stale raw object pointer must not be dereferenced while discovering
        // Outer ownership. The registry check is address-based and does not inspect
        // the pointed-to object's memory.
        FObjectRegistry& Registry = FObjectRegistry::Get();
        if (!Registry.IsRegisteredInstance(Referenced) ||
            Registry.IsObjectBeingDestroyed(Referenced))
        {
            Discovery->bValid = false;
            return;
        }

        if (Discovery->Seen.find(Referenced) == Discovery->Seen.end())
        {
            if (Discovery->Pending.size() >= Discovery->MaxObjects)
            {
                Discovery->bValid = false;
                return;
            }
            Discovery->Seen.insert(Referenced);
            Discovery->Pending.push_back(Referenced);
        }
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
        FObjectRegistry& Registry = FObjectRegistry::Get();
        if (!Root || !Registry.IsRegisteredInstance(Root) ||
            Registry.IsObjectBeingDestroyed(Root) || Root->IsTemplateObject())
            return false;

        FGraphDiscovery Discovery;
        Discovery.MaxObjects = Archive.GetMaxContainerElements();
        if (Discovery.MaxObjects == 0)
            return false;
        Discovery.Seen.insert(Root);
        Discovery.Pending.push_back(Root);
        try
        {
            for (size_t Index = 0; Index < Discovery.Pending.size(); ++Index)
            {
                RObject* Object = Discovery.Pending[Index];
                if (!Object || !Registry.IsRegisteredInstance(Object) ||
                    Registry.IsObjectBeingDestroyed(Object))
                    return false;
                const FClassInfo* Class = Object->GetClass();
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
                    std::unordered_set<RObject*> OuterChain;
                    while (Ancestor && Ancestor != Root)
                    {
                        if (!Registry.IsRegisteredInstance(Ancestor) ||
                            Registry.IsObjectBeingDestroyed(Ancestor) ||
                            !OuterChain.insert(Ancestor).second)
                            return false; // A stale owner or cycle makes the graph invalid.

                        if (Discovery.Seen.find(Ancestor) == Discovery.Seen.end())
                        {
                            if (Discovery.Pending.size() >= Discovery.MaxObjects)
                                return false;
                            Discovery.Seen.insert(Ancestor);
                            Discovery.Pending.push_back(Ancestor);
                        }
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
                    &Archive) || !Discovery.bValid)
                    return false;

                // Named default subobjects are part of the owner's declared structure, not
                // arbitrary Outer-owned runtime children. Persist them even when no reflected
                // pointer property happens to reference them. Ordinary dynamic children remain
                // graph roots only when reached through reflected references.
                for (RObject* Child : Object->GetChildren())
                {
                    if (!Child || !Registry.IsRegisteredInstance(Child) ||
                        Registry.IsObjectBeingDestroyed(Child) ||
                        Child->GetOuter() != Object)
                        return false;

                    if (Child->IsDefaultSubobject() &&
                        Discovery.Seen.find(Child) == Discovery.Seen.end())
                    {
                        if (Discovery.Pending.size() >= Discovery.MaxObjects)
                            return false;
                        Discovery.Seen.insert(Child);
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
        const std::unordered_map<const RObject*, uint64_t>* ObjectsBeingSaved = nullptr;
    };

    bool SerializeGraphReference(FArchive& Ar, void*& Reference, void* Context)
    {
        FString PersistentID;
        if (Ar.IsSaving())
        {
            RObject* Object = static_cast<RObject*>(Reference);
            if (Object)
            {
                const auto* ReferenceContext =
                    static_cast<const FGraphReferenceContext*>(Context);
                const auto* GraphObjects = ReferenceContext
                    ? ReferenceContext->ObjectsBeingSaved
                    : nullptr;
                const auto SavedObject = GraphObjects
                    ? GraphObjects->find(Object)
                    : std::unordered_map<const RObject*, uint64_t>::const_iterator{};
                FObjectRegistry& Registry = FObjectRegistry::Get();
                if (!Registry.IsRegisteredInstance(Object) ||
                    Registry.IsObjectBeingDestroyed(Object) ||
                    !GraphObjects || SavedObject == GraphObjects->end() ||
                    SavedObject->second != Object->GetUniqueID())
                {
                    // Do not write a reference that the graph discovery pass did not
                    // include. Such a file would be guaranteed to fail when loaded.
                    Ar.SetError();
                    return false;
                }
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
            // Every non-null graph reference must resolve inside this graph. Never
            // bind a missing or corrupt identity to an unrelated live object.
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
        FString ClassPath;
        FString PersistentID;
        FString DefaultSubobjectName;
        FString OuterPersistentID;
        const FClassInfo* Class = nullptr;
        RObject* Object = nullptr;
    };

    bool ReadRecordHeader(FArchive& Ar, FGraphRecord& Record)
    {
        uint32_t Tag = 0;
        Ar << Tag;
        if (Ar.IsError() || Tag != ObjectRecordTag)
        {
            Ar.SetError();
            return false;
        }
        Ar << Record.ClassPath;
        Ar << Record.PersistentID;
        Ar << Record.DefaultSubobjectName;
        Ar << Record.OuterPersistentID;
        if (Ar.IsError() || Record.ClassPath.IsEmpty() ||
            Record.PersistentID.IsEmpty())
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
    try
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
    uint32_t Count = static_cast<uint32_t>(Objects.size());
    Ar << Tag;
    Ar << Count;
    if (Ar.IsError())
        return false;

    // Store every envelope before any payload. This is what lets the loader
    // construct the complete identity table before the first reference is read.
    for (size_t Index = 0; Index < Objects.size(); ++Index)
        if (!WriteRecordHeader(Ar, Objects[Index], Index == 0))
            return false;

    std::unordered_map<const RObject*, uint64_t> GraphObjects;
    try
    {
        GraphObjects.reserve(Objects.size());
        for (RObject* Object : Objects)
        {
            if (!Object || !FObjectRegistry::Get().IsRegisteredInstance(Object))
            {
                Ar.SetError();
                return false;
            }
            GraphObjects.emplace(Object, Object->GetUniqueID());
        }
    }
    catch (...)
    {
        Ar.SetError();
        return false;
    }

    FGraphReferenceContext ReferenceContext;
    ReferenceContext.ObjectsBeingSaved = &GraphObjects;
    FScopedReferenceSerializer ReferenceSerializer(
        Ar, &SerializeGraphReference, &ReferenceContext);
    for (RObject* Object : Objects)
    {
        const auto SavedObject = GraphObjects.find(Object);
        if (!FObjectRegistry::Get().IsRegisteredInstance(Object) ||
            FObjectRegistry::Get().IsObjectBeingDestroyed(Object) ||
            SavedObject == GraphObjects.end() ||
            SavedObject->second != Object->GetUniqueID())
        {
            Ar.SetError();
            return false;
        }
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
    catch (...)
    {
        Ar.SetError();
        return false;
    }
}

namespace
{
class FScopedObjectGraphLoadRollback
{
public:
    FScopedObjectGraphLoadRollback(
        FObjectRegistry& InRegistry,
        TArray<uint64_t>& InCreatedInstanceIDs)
        : Registry(InRegistry), CreatedInstanceIDs(InCreatedInstanceIDs)
    {
    }

    ~FScopedObjectGraphLoadRollback()
    {
        if (bActive)
        {
            try
            {
                Registry.RollbackObjectGraphLoad(CreatedInstanceIDs);
            }
            catch (...)
            {
                // Preserve the original load failure. The registry reports rollback
                // failures (for example, an escaped strong handle) through its log.
            }
        }
    }

    void Commit()
    {
        if (!bActive)
            return;
        Registry.CommitObjectGraphLoad(CreatedInstanceIDs);
        bActive = false;
    }

    FScopedObjectGraphLoadRollback(const FScopedObjectGraphLoadRollback&) = delete;
    FScopedObjectGraphLoadRollback& operator=(const FScopedObjectGraphLoadRollback&) = delete;

private:
    FObjectRegistry& Registry;
    TArray<uint64_t>& CreatedInstanceIDs;
    bool bActive = true;
};

bool LoadObjectGraphInternal(
    FArchive& Ar,
    RObject*& OutRoot,
    RObject* Outer,
    const FClassInfo* RequiredBaseClass,
    const FClassInfo* RequiredExactClass,
    bool bGenerateNewIdentities)
{
    OutRoot = nullptr;
    try
    {
        if (Ar.IsSaving() || !Outer)
        {
            Ar.SetError();
            return false;
        }

        uint32_t Tag = 0;
        uint32_t Count = 0;
        Ar << Tag;
        if (Ar.IsError() || Tag != ObjectGraphTag)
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
        std::unordered_set<std::string> DefaultSubobjectKeys;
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
            if (!ReadRecordHeader(Ar, Record))
                return false;
            if (!PersistentIDs.insert(Record.PersistentID.CStr()).second)
            {
                Ar.SetError();
                return false;
            }
            if (!Record.DefaultSubobjectName.IsEmpty())
            {
                std::string Key(Record.OuterPersistentID.CStr(),
                    static_cast<size_t>(Record.OuterPersistentID.Len()));
                Key.push_back('\0');
                Key.append(Record.DefaultSubobjectName.CStr(),
                    static_cast<size_t>(Record.DefaultSubobjectName.Len()));
                if (!DefaultSubobjectKeys.insert(std::move(Key)).second)
                {
                    Ar.SetError();
                    return false;
                }
            }
            Record.Class = Registry.ResolveClass(Record.ClassPath);
            if (!Record.Class)
            {
                Ar.SetError();
                return false;
            }
        }

        // Current records describe a self-contained ownership tree. Validate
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
        FScopedObjectGraphLoadRollback LoadRollback(Registry, CreatedInstanceIDs);

        // The registry records every instance created during this scope, including constructor
        // subobjects whose explicit Outer is not one of the serialized graph members. Graph
        // records are constructed parent-first with their actual Outer already available.
        for (const size_t Index : ConstructionOrder)
        {
            FGraphRecord& Record = Records[Index];
            RObject* RecordOuter = Outer;
            if (Index != 0)
            {
                const auto Parent = RecordIndices.find(Record.OuterPersistentID.CStr());
                if (Parent == RecordIndices.end() || !Records[Parent->second].Object)
                {
                    Ar.SetError();
                    return false;
                }
                RecordOuter = Records[Parent->second].Object;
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
                return false;
            }
            if (Index == 0)
                Root = Record.Object;
            if (!bGenerateNewIdentities &&
                !Registry.RestorePersistentID(Record.Object, Record.PersistentID))
            {
                Ar.SetError();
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
            return false;
        }

        {
            FGraphReferenceContext ReferenceContext;
            ReferenceContext.ObjectsByPersistentID = &ObjectsByPersistentID;
            FScopedReferenceSerializer ReferenceSerializer(Ar, &SerializeGraphReference, &ReferenceContext);
            for (FGraphRecord& Record : Records)
                if (!SerializeGraphPayload(Ar, Record))
                    break;
        }
        if (Ar.IsError())
            return false;

        LoadRollback.Commit();
        OutRoot = Root;
        return true;
        }
    catch (...)
    {
        Ar.SetError();
        OutRoot = nullptr;
        return false;
    }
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
    FScopedArchivePurpose Purpose(Ar, EArchivePurpose::Duplicate);
    return LoadObjectGraphInternal(
        Ar, OutRoot, Outer, RequiredBaseClass, RequiredExactClass, true);
}
