#include "GameFramework/WorldObject.h"
#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "GameFramework/Components/Component.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Serialization.h"

#include <unordered_set>

namespace
{
    void AppendOwnedChildIDs(const RObject& Owner, TArray<uint64_t>& OutIDs)
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        for (RObject* Child : Owner.GetChildren())
            if (Child && Registry.IsRegisteredInstance(Child) &&
                Child->GetOuter() == &Owner)
                OutIDs.Add(Child->GetUniqueID());
    }

    bool IsOwnedWithin(const RObject& Object, const RObject& PotentialOuter)
    {
        FObjectRegistry& Registry = FObjectRegistry::Get();
        std::unordered_set<const RObject*> Seen;
        for (RObject* Current = Object.GetOuter(); Current;)
        {
            if (!Registry.IsRegisteredInstance(Current) ||
                !Seen.insert(Current).second)
                return false;
            if (Current == &PotentialOuter)
                return true;
            Current = Current->GetOuter();
        }
        return false;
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

    // Nested objects do not appear in the World's root-object list. Queue them when
    // their nearest WObject owner is already playing so a runtime-created child still
    // receives BeginPlay after its full derived PostConstruct chain returns.
    if (RWorld* World = GetWorld())
        if (WObject* Owner = GetTypedOuter<WObject>();
            Owner && Owner->HasBegunPlayInCurrentWorld())
            World->QueueBeginPlayObject(*this);
}

bool WObject::HasBegunPlayInCurrentWorld() const
{
    RWorld* World = GetWorld();
    return World && bHasBegunPlay &&
        BegunPlayWorldId == World->GetUniqueID();
}

void WObject::EndPlayHierarchy(RWorld* EndingWorld)
{
    FThreadContext::CheckGameThread("WObject::EndPlayHierarchy");
    if (!bHasBegunPlay)
        return;

    struct FChildPlayState
    {
        uint64_t ObjectId = 0;
        uint64_t LifecycleSerial = 0;
    };

    const uint64_t EndedWorldId = BegunPlayWorldId;
    const uint64_t EndedLifecycleSerial = PlayLifecycleSerial;
    TArray<uint64_t> ChildIDs;
    TArray<FChildPlayState> ChildStates;
    CollectOwnedWorldObjectIDs(*this, ChildIDs);
    ChildStates.Reserve(ChildIDs.Num());
    for (uint64_t ChildId : ChildIDs)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId));
            Child && Child->bHasBegunPlay &&
            Child->BegunPlayWorldId == EndedWorldId)
            ChildStates.Add({ChildId, Child->PlayLifecycleSerial});

    // Clear the state before invoking user code. If an EndPlay callback reparents
    // this object beneath another active owner in the same World, the hierarchy
    // notification can begin the new lifecycle without the old teardown clearing it.
    bHasBegunPlay = false;
    BegunPlayWorldId = 0;
    EndPlay(EndingWorld);

    // User callbacks can destroy, reparent, or restart this hierarchy. Do not tear
    // down a new play session that began while the old session was ending.
    if (PlayLifecycleSerial != EndedLifecycleSerial)
        return;

    for (int32_t Index = ChildStates.Num() - 1; Index >= 0; --Index)
    {
        if (PlayLifecycleSerial != EndedLifecycleSerial)
            return;

        const FChildPlayState& ChildState = ChildStates[Index];
        WObject* Child =
            Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildState.ObjectId));
        if (!Child || !IsOwnedWithin(*Child, *this) ||
            !Child->bHasBegunPlay ||
            Child->BegunPlayWorldId != EndedWorldId ||
            Child->PlayLifecycleSerial != ChildState.LifecycleSerial)
            continue;
        Child->EndPlayHierarchy(EndingWorld);
    }
}

void WObject::BeginDestroy()
{
    FThreadContext::CheckGameThread("WObject::BeginDestroy");
    if (bHasBegunPlay)
    {
        RWorld* EndingWorld =
            Cast<RWorld>(FObjectRegistry::Get().FindInstance(BegunPlayWorldId));
        EndPlayHierarchy(EndingWorld);
    }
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
    RWorld* World = GetWorld();
    const bool bIsWorldRoot =
        IsWorldPersistent() && World && !World->IsShuttingDown() &&
        GetTypedOuter<WObject>() == nullptr;
    const uint64_t WorldId = bIsWorldRoot ? World->GetUniqueID() : 0;
    if (RegisteredWorldId == WorldId)
        return;

    if (RegisteredWorldId != 0)
    {
        if (RWorld* PreviousWorld = Cast<RWorld>(FObjectRegistry::Get().FindInstance(RegisteredWorldId)))
            PreviousWorld->UnregisterWorldObject(GetUniqueID());
    }

    RegisteredWorldId = WorldId;
    if (bIsWorldRoot)
        World->RegisterWorldObject(*this);
}

void WObject::BeginPlay()
{
    RWorld* World = GetWorld();
    if (!World || !World->HasBegunPlay() || World->IsShuttingDown())
        return;

    const uint64_t CurrentWorldId = World->GetUniqueID();
    if (bHasBegunPlay && BegunPlayWorldId == CurrentWorldId)
        return;

    bHasBegunPlay = true;
    BegunPlayWorldId = CurrentWorldId;
    ++PlayLifecycleSerial;
    if (PlayLifecycleSerial == 0)
        ++PlayLifecycleSerial;

    // Snapshot the complete set of components owned through plain RObject
    // intermediaries, then let their OnRegister callbacks finish before BeginPlay.
    CollectOwnedWorldObjectIDs(*this, ChildObjectSnapshot);
    for (uint64_t ChildId : ChildObjectSnapshot)
    {
        WComponent* Component =
            Cast<WComponent>(FObjectRegistry::Get().FindInstance(ChildId));
        if (Component && IsOwnedWithin(*Component, *this) &&
            Component->GetTypedOuter<WObject>() == this &&
            Component->GetWorld() == World)
            Component->RefreshRegistration();

        if (!bHasBegunPlay || BegunPlayWorldId != CurrentWorldId)
            return;
    }

    // Registration callbacks may mutate the ownership tree. Take the WObject
    // dispatch snapshot afterward so newly-created nested objects are included.
    CollectOwnedWorldObjectIDs(*this, ChildObjectSnapshot);
    for (uint64_t ChildId : ChildObjectSnapshot)
    {
        WObject* Child =
            Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId));
        if (Child && IsOwnedWithin(*Child, *this) &&
            Child->GetTypedOuter<WObject>() == this &&
            Child->GetWorld() == World)
            Child->BeginPlay();

        if (!bHasBegunPlay || BegunPlayWorldId != CurrentWorldId)
            return;
    }
}

void WObject::Tick(float DeltaTime)
{
    // Preserve nested WObject ticking when the Outer chain contains plain RObjects.
    const uint64_t CurrentWorldId = BegunPlayWorldId;
    CollectOwnedWorldObjectIDs(*this, ChildObjectSnapshot);
    for (uint64_t ChildId : ChildObjectSnapshot)
    {
        WObject* Child =
            Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId));
        if (Child && bHasBegunPlay && BegunPlayWorldId == CurrentWorldId &&
            IsOwnedWithin(*Child, *this) &&
            Child->GetTypedOuter<WObject>() == this &&
            Child->GetWorld() == GetWorld())
            Child->Tick(DeltaTime);
    }
}

bool WObject::CanChangeOuterHierarchy(
    RObject* ChangedAncestor,
    RObject* PreviousOuter,
    RObject* NewOuter) const
{
    (void)ChangedAncestor;
    (void)PreviousOuter;

    RWorld* CurrentWorld = GetWorld();
    if (!CurrentWorld)
        return true;

    RWorld* DestinationWorld = Cast<RWorld>(NewOuter);
    if (!DestinationWorld && NewOuter)
        DestinationWorld = NewOuter->GetTypedOuter<RWorld>();

    // A World owns its gameplay hierarchy. Move the hierarchy only within that World;
    // destroy it with the old World and create/load new instances in the destination.
    return DestinationWorld == CurrentWorld;
}

void WObject::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    RObject::OnOuterChanged(PreviousOuter, NewOuter);

    RWorld* CurrentWorld = GetWorld();
    WObject* CurrentOwner = GetTypedOuter<WObject>();
    const bool bShouldRemainInPlay =
        CurrentWorld && CurrentWorld->HasBegunPlay() &&
        !CurrentWorld->IsShuttingDown() &&
        (!CurrentOwner || CurrentOwner->HasBegunPlayInCurrentWorld());
    const uint64_t CurrentWorldId = CurrentWorld ? CurrentWorld->GetUniqueID() : 0;
    if (bHasBegunPlay &&
        (!bShouldRemainInPlay || BegunPlayWorldId != CurrentWorldId))
    {
        RWorld* PreviousWorld =
            Cast<RWorld>(FObjectRegistry::Get().FindInstance(BegunPlayWorldId));
        EndPlayHierarchy(PreviousWorld ? PreviousWorld : CurrentWorld);
    }

    RefreshWorldObjectRegistration();
}

void WObject::OnOuterHierarchyChanged(
    RObject* ChangedAncestor,
    RObject* PreviousOuter,
    RObject* NewOuter)
{
    RObject::OnOuterHierarchyChanged(ChangedAncestor, PreviousOuter, NewOuter);
    RefreshWorldObjectRegistration();

    RWorld* World = GetWorld();
    WObject* Owner = GetTypedOuter<WObject>();
    const bool bShouldBeInPlay =
        World && World->HasBegunPlay() && !World->IsShuttingDown() &&
        (!Owner || Owner->HasBegunPlayInCurrentWorld());
    const uint64_t CurrentWorldId = World ? World->GetUniqueID() : 0;

    if (bHasBegunPlay &&
        (!bShouldBeInPlay || BegunPlayWorldId != CurrentWorldId))
    {
        RWorld* PreviousWorld =
            Cast<RWorld>(FObjectRegistry::Get().FindInstance(BegunPlayWorldId));
        EndPlayHierarchy(PreviousWorld ? PreviousWorld : World);
    }
    if (!bHasBegunPlay && bShouldBeInPlay)
        BeginPlay();
}
