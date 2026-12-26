#include "GameFramework/WorldObject.h"
#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "GameFramework/Components/Component.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Serialization.h"

namespace
{
    void AppendOwnedChildIDs(const RObject& Owner, TArray<uint64_t>& OutIDs)
    {
        for (RObject* Child : Owner.GetChildren())
            if (Child)
                OutIDs.Add(Child->GetUniqueID());
    }

    // Collect WObject descendants owned through plain RObject intermediaries.
    // Stop at each WObject boundary; its own BeginPlay/Tick handles its subtree.
    void CollectOwnedWorldObjectIDs(const RObject& Owner, TArray<uint64_t>& OutIDs)
    {
        OutIDs.Empty();
        AppendOwnedChildIDs(Owner, OutIDs);

        for (int32_t Index = 0; Index < OutIDs.Num(); ++Index)
        {
            RObject* Child = FObjectRegistry::Get().FindInstance(OutIDs[Index]);
            if (!Child || Cast<WObject>(Child))
                continue;
            AppendOwnedChildIDs(*Child, OutIDs);
        }
    }

    // Reparenting changes the World inherited by every descendant, so this walk
    // deliberately traverses through WObjects as well as plain RObject intermediaries.
    void CollectAllOwnedObjectIDs(const RObject& Owner, TArray<uint64_t>& OutIDs)
    {
        OutIDs.Empty();
        AppendOwnedChildIDs(Owner, OutIDs);

        for (int32_t Index = 0; Index < OutIDs.Num(); ++Index)
        {
            RObject* Child = FObjectRegistry::Get().FindInstance(OutIDs[Index]);
            if (Child)
                AppendOwnedChildIDs(*Child, OutIDs);
        }
    }
}

WObject::WObject()
{
    // WComponent derives from WObject. The concrete reflected class is already assigned
    // by RObject's constructor, so inspect that metadata and avoid declaring an actor root
    // for any component class. Virtual dispatch cannot reach a derived override here.
    const FClassInfo* ComponentClass =
        FObjectRegistry::Get().FindClass(WComponent::StaticClassName());
    const FClassInfo* ConstructingClass = GetClass();
    const bool bIsComponent =
        ComponentClass && ConstructingClass && ConstructingClass->IsChildOf(ComponentClass);

    if (!bIsComponent)
        RootComponent = CreateDefaultSubobject<WSceneComponent>("RootComponent");
}

RWorld* WObject::GetWorld() const
{
    return GetTypedOuter<RWorld>();
}

void WObject::Serialize(FArchive& Ar)
{
    RObject::Serialize(Ar);
}

void WObject::RegisterComponent(WComponent* Component)
{
    FThreadContext::CheckGameThread("WObject::RegisterComponent");
    if (Component && !Components.Contains(Component))
        Components.Add(Component);
}

void WObject::UnregisterComponent(WComponent* Component)
{
    FThreadContext::CheckGameThread("WObject::UnregisterComponent");
    for (int32_t Index = Components.Num() - 1; Index >= 0; --Index)
        if (Components[Index] == Component)
            Components.RemoveAtSwap(Index);
}

void WObject::PostConstruct()
{
    FThreadContext::CheckGameThread("WObject::PostConstruct");
    RObject::PostConstruct();
    RefreshWorldObjectRegistration();
}

void WObject::BeginDestroy()
{
    FThreadContext::CheckGameThread("WObject::BeginDestroy");
    if (RegisteredWorldId != 0)
    {
        if (RWorld* World = Cast<RWorld>(FObjectRegistry::Get().FindInstance(RegisteredWorldId)))
            World->UnregisterWorldObject(GetUniqueID());
        RegisteredWorldId = 0;
    }
    RObject::BeginDestroy();
}

void WObject::RefreshWorldObjectRegistration()
{
    RWorld* World = Cast<RWorld>(GetOuter());
    const uint64_t WorldId = World ? World->GetUniqueID() : 0;
    if (RegisteredWorldId == WorldId)
        return;

    if (RegisteredWorldId != 0)
    {
        if (RWorld* PreviousWorld = Cast<RWorld>(FObjectRegistry::Get().FindInstance(RegisteredWorldId)))
            PreviousWorld->UnregisterWorldObject(GetUniqueID());
    }

    RegisteredWorldId = WorldId;
    if (World)
        World->RegisterWorldObject(*this);
}

void WObject::BeginPlay()
{
    RWorld* World = GetWorld();
    const uint64_t CurrentWorldId = World ? World->GetUniqueID() : 0;
    if (bHasBegunPlay && BegunPlayWorldId == CurrentWorldId)
        return;

    bHasBegunPlay = true;
    BegunPlayWorldId = CurrentWorldId;

    // Snapshot the complete set of components owned through plain RObject
    // intermediaries, then let their OnRegister callbacks finish before BeginPlay.
    CollectOwnedWorldObjectIDs(*this, ChildObjectSnapshot);
    for (uint64_t ChildId : ChildObjectSnapshot)
        if (WComponent* Component = Cast<WComponent>(
                FObjectRegistry::Get().FindInstance(ChildId)))
            Component->RefreshRegistration();

    // Registration callbacks may mutate the ownership tree. Take the WObject
    // dispatch snapshot afterward so newly-created nested objects are included.
    CollectOwnedWorldObjectIDs(*this, ChildObjectSnapshot);
    for (uint64_t ChildId : ChildObjectSnapshot)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId)))
            Child->BeginPlay();
}

void WObject::Tick(float DeltaTime)
{
    // Preserve nested WObject ticking when the Outer chain contains plain RObjects.
    CollectOwnedWorldObjectIDs(*this, ChildObjectSnapshot);
    for (uint64_t ChildId : ChildObjectSnapshot)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId)))
            Child->Tick(DeltaTime);
}

void WObject::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    RObject::OnOuterChanged(PreviousOuter, NewOuter);

    RefreshWorldObjectRegistration();

    // Reparenting changes the World inherited by every descendant. Walk the
    // complete RObject ownership tree, including non-world-object intermediaries.
    TArray<uint64_t> PendingIDs;
    CollectAllOwnedObjectIDs(*this, PendingIDs);
    for (uint64_t ChildId : PendingIDs)
    {
        RObject* Child = FObjectRegistry::Get().FindInstance(ChildId);
        if (WComponent* Component = Cast<WComponent>(Child))
        {
            Component->RefreshRegistration();
            if (WSceneComponent* SceneComponent = Cast<WSceneComponent>(Component))
                SceneComponent->RefreshAttachmentAfterWorldChange();
        }
    }
}
