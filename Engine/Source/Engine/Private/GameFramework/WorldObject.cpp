#include "GameFramework/WorldObject.h"
#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "GameFramework/Components/Component.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Serialization.h"

WObject::WObject()
{
    // WComponent derives from WObject, so its base constructors run this body before
    // WComponent::WComponent() can suppress the actor root. The concrete reflected class
    // is already assigned by RObject's constructor; inspect that metadata rather than
    // relying on virtual dispatch, which cannot reach a derived override during construction.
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
        {
            Component->RefreshRegistration();
            if (WSceneComponent* SceneComponent = Cast<WSceneComponent>(Component))
                SceneComponent->RefreshAttachmentAfterWorldChange();
        }

        for (RObject* Child : Object->GetChildren())
            if (WObject* ChildObject = Cast<WObject>(Child))
                PendingObjects.Add(ChildObject);
    }

}
