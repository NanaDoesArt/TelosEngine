#include "GameFramework/WorldObject.h"
#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "GameFramework/Components/Component.h"

RWorld* WObject::GetWorld() const
{
    return GetTypedOuter<RWorld>();
}

void WObject::PostConstruct()
{
    FThreadContext::CheckGameThread("WObject::PostConstruct");
    RObject::PostConstruct();
    RefreshWorldObjectRegistration();

    // Top-level actors are started by their World registration path. Nested non-component
    // objects created after BeginPlay has started must begin immediately; components wait
    // until WComponent has completed its OnRegister callback.
    if (!Cast<RWorld>(GetOuter()) && !Cast<WComponent>(this))
    {
        if (RWorld* World = GetWorld(); World && World->HasBegunPlay())
            BeginPlay();
    }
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
    if (bHasBegunPlay)
        return;
    bHasBegunPlay = true;

    // Ensure immediate child components have completed OnRegister before any child
    // receives BeginPlay. This is relevant when the object enters an active World later.
    for (RObject* Child : GetChildren())
        if (WComponent* Component = Cast<WComponent>(Child))
            Component->RefreshRegistration();

    // Snapshot IDs before invoking children: callbacks may mutate the ownership tree.
    // Reuse this object's storage instead of allocating a temporary array per actor.
    ChildObjectSnapshot.Empty(GetChildren().Num());
    for (RObject* Child : GetChildren())
        ChildObjectSnapshot.Add(Child->GetUniqueID());

    for (uint64_t ChildId : ChildObjectSnapshot)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId)))
            Child->BeginPlay();
}

void WObject::Tick(float DeltaTime)
{
    // The same snapshot contract applies during Tick, but the storage persists across
    // frames so objects with children do not allocate a fresh ID array every frame.
    ChildObjectSnapshot.Empty(GetChildren().Num());
    for (RObject* Child : GetChildren())
        ChildObjectSnapshot.Add(Child->GetUniqueID());

    for (uint64_t ChildId : ChildObjectSnapshot)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId)))
            Child->Tick(DeltaTime);
}

void WObject::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    RObject::OnOuterChanged(PreviousOuter, NewOuter);

    RefreshWorldObjectRegistration();

    // A component must enter its new World before child components update their registration.
    if (WComponent* Component = Cast<WComponent>(this))
        Component->RefreshRegistration();

    // Reparenting a scene object changes the World inherited by every descendant.
    // Refresh only this subtree on that lifecycle event, never during normal World Tick.
    TArray<WObject*> PendingObjects;
    for (RObject* Child : GetChildren())
        if (WObject* ChildObject = Cast<WObject>(Child))
            PendingObjects.Add(ChildObject);

    while (!PendingObjects.IsEmpty())
    {
        WObject* Object = PendingObjects[PendingObjects.Num() - 1];
        PendingObjects.RemoveAt(PendingObjects.Num() - 1);
        if (!Object)
            continue;

        if (WComponent* Component = Cast<WComponent>(Object))
            Component->RefreshRegistration();

        for (RObject* Child : Object->GetChildren())
            if (WObject* ChildObject = Cast<WObject>(Child))
                PendingObjects.Add(ChildObject);
    }

    // Register every component in the moved subtree before starting any nested object.
    // Root actors are handled by RegisterWorldObject; nested non-component objects begin here.
    if (!Cast<RWorld>(GetOuter()) && !Cast<WComponent>(this))
    {
        if (RWorld* World = GetWorld(); World && World->HasBegunPlay())
            BeginPlay();
    }
}
