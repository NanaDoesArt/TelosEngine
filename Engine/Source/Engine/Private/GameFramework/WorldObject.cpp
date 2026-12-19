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
    TArray<uint64_t> ChildIDs;
    for (RObject* Child : GetChildren())
        ChildIDs.Add(Child->GetUniqueID());

    for (uint64_t ChildID : ChildIDs)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildID)))
            Child->BeginPlay();
}

void WObject::Tick(float DeltaTime)
{
    TArray<uint64_t> ChildIDs;
    for (RObject* Child : GetChildren())
        ChildIDs.Add(Child->GetUniqueID());

    for (uint64_t ChildID : ChildIDs)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildID)))
            Child->Tick(DeltaTime);
}

void WObject::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    RObject::OnOuterChanged(PreviousOuter, NewOuter);

    RefreshWorldObjectRegistration();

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
}
