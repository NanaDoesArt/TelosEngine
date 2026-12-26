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

    // Components and nested WObjects can sit below plain RObject subobjects.
    // Traverse those intermediaries, but stop at a WObject boundary: that object's
    // own lifecycle method is responsible for its component/object subtree.
    void RefreshComponentsOwnedBy(WObject& Owner)
    {
        TArray<uint64_t> PendingIDs;
        AppendOwnedChildIDs(Owner, PendingIDs);

        for (int32_t Index = 0; Index < PendingIDs.Num(); ++Index)
        {
            RObject* Child = FObjectRegistry::Get().FindInstance(PendingIDs[Index]);
            if (!Child)
                continue;

            if (WObject* WorldObject = Cast<WObject>(Child))
            {
                if (WComponent* Component = Cast<WComponent>(WorldObject))
                    Component->RefreshRegistration();
                continue;
            }

            AppendOwnedChildIDs(*Child, PendingIDs);
        }
    }

    void CollectOwnedWorldObjectIDs(const RObject& Owner, TArray<uint64_t>& OutIDs)
    {
        TArray<uint64_t> PendingIDs;
        AppendOwnedChildIDs(Owner, PendingIDs);

        for (int32_t Index = 0; Index < PendingIDs.Num(); ++Index)
        {
            RObject* Child = FObjectRegistry::Get().FindInstance(PendingIDs[Index]);
            if (!Child)
                continue;

            if (Cast<WObject>(Child))
            {
                OutIDs.Add(Child->GetUniqueID());
                continue;
            }

            AppendOwnedChildIDs(*Child, PendingIDs);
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

    // Register components owned through plain RObject intermediaries before
    // invoking BeginPlay on nested WObjects.
    RefreshComponentsOwnedBy(*this);

    ChildObjectSnapshot.Empty();
    CollectOwnedWorldObjectIDs(*this, ChildObjectSnapshot);
    for (uint64_t ChildId : ChildObjectSnapshot)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildId)))
            Child->BeginPlay();
}


void WObject::Tick(float DeltaTime)
{
    // Preserve nested WObject ticking when the Outer chain contains plain RObjects.
    ChildObjectSnapshot.Empty();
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
    AppendOwnedChildIDs(*this, PendingIDs);
    for (int32_t Index = 0; Index < PendingIDs.Num(); ++Index)
    {
        RObject* Child = FObjectRegistry::Get().FindInstance(PendingIDs[Index]);
        if (!Child)
            continue;

        if (WComponent* Component = Cast<WComponent>(Child))
        {
            Component->RefreshRegistration();
            if (WSceneComponent* SceneComponent = Cast<WSceneComponent>(Component))
                SceneComponent->RefreshAttachmentAfterWorldChange();
        }

        AppendOwnedChildIDs(*Child, PendingIDs);
    }
}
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
