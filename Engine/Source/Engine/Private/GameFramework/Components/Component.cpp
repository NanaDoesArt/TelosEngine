#include "GameFramework/Components/Component.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Object/Object.h"

WComponent::WComponent() = default;

void WComponent::PostConstruct()
{
    FThreadContext::CheckGameThread("WComponent::PostConstruct");
    WObject::PostConstruct();

    if (WObject* Owner = GetOwner())
        Owner->RegisterComponent(this);

    // Outer owns the component; the attachment tree composes its spatial transform.
    if (WSceneComponent* SceneComponent = Cast<WSceneComponent>(this))
    {
        WObject* Owner = GetOwner();
        WSceneComponent* Root = Owner ? Owner->GetRootComponent() : nullptr;
        if (Root && Root != SceneComponent && !SceneComponent->GetAttachParent())
            SceneComponent->AttachToComponent(Root, false);
    }

    bPostConstructed = true;
    RefreshRegistration();
}

void WComponent::RefreshRegistration(bool bForce)
{
    FThreadContext::CheckGameThread("WComponent::RefreshRegistration");
    if (!bPostConstructed)
        return;

    RWorld* CurrentWorld = GetWorld();
    if (RegisteredWorld == CurrentWorld && !bForce)
        return;

    UnregisterComponent();
    if (!CurrentWorld || !CurrentWorld->IsRuntimeContextReady() ||
        CurrentWorld->IsShuttingDown())
        return;

    RegisteredWorld = CurrentWorld;
    OnRegister();
}

void WComponent::UnregisterComponent()
{
    FThreadContext::CheckGameThread("WComponent::UnregisterComponent");
    if (!RegisteredWorld)
        return;

    // Keep RegisteredWorld available during the callback so derived components
    // can remove their scene/physics state from the correct owning World.
    OnUnregister();
    RegisteredWorld = nullptr;
}

void WComponent::BeginDestroy()
{
    FThreadContext::CheckGameThread("WComponent::BeginDestroy");
    if (bHasBegunPlay)
    {
        RWorld* EndingWorld =
            Cast<RWorld>(FObjectRegistry::Get().FindInstance(BegunPlayWorldId));
        EndPlayHierarchy(EndingWorld);
    }
    UnregisterComponent();
    if (WObject* Owner = GetOwner())
        Owner->UnregisterComponent(this);
    WObject::BeginDestroy();
}

void WComponent::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    FThreadContext::CheckGameThread("WComponent::OnOuterChanged");

    // The immediate Outer may be a plain RObject intermediary. Resolve the previous
    // owner from its outer chain, while GetOwner() resolves the new nearest WObject.
    WObject* PreviousOwner = Cast<WObject>(PreviousOuter);
    if (!PreviousOwner && PreviousOuter)
        PreviousOwner = PreviousOuter->GetTypedOuter<WObject>();

    WObject::OnOuterChanged(PreviousOuter, NewOuter);

    WObject* NewOwner = GetOwner();
    if (PreviousOwner != NewOwner)
    {
        if (PreviousOwner)
            PreviousOwner->UnregisterComponent(this);
        if (NewOwner)
            NewOwner->RegisterComponent(this);
    }

    RefreshRegistration();
}

void WComponent::OnOuterHierarchyChanged(
    RObject* ChangedAncestor,
    RObject* PreviousOuter,
    RObject* NewOuter)
{
    FThreadContext::CheckGameThread("WComponent::OnOuterHierarchyChanged");

    // Find a WObject owner between this component and the moved ancestor. If none
    // exists, the old owner came from the moved ancestor's previous Outer chain.
    WObject* PreviousOwner = nullptr;
    for (RObject* Current = GetOuter();
         Current && Current != ChangedAncestor;
         Current = Current->GetOuter())
    {
        if (WObject* Owner = Cast<WObject>(Current))
        {
            PreviousOwner = Owner;
            break;
        }
    }
    if (!PreviousOwner && PreviousOuter &&
        FObjectRegistry::Get().IsRegisteredInstance(PreviousOuter))
    {
        PreviousOwner = Cast<WObject>(PreviousOuter);
        if (!PreviousOwner)
            PreviousOwner = PreviousOuter->GetTypedOuter<WObject>();
    }

    WObject* NewOwner = GetOwner();
    if (PreviousOwner != NewOwner)
    {
        if (PreviousOwner)
            PreviousOwner->UnregisterComponent(this);
        if (NewOwner)
            NewOwner->RegisterComponent(this);
    }

    RefreshRegistration();
    if (WSceneComponent* SceneComponent = Cast<WSceneComponent>(this))
        SceneComponent->RefreshAttachmentAfterWorldChange();

    WObject* Owner = GetOwner();
    RWorld* World = GetWorld();
    const bool bOwnerPlaying =
        Owner && World && World->HasBegunPlay() && !World->IsShuttingDown() &&
        Owner->HasBegunPlayInCurrentWorld();
    const uint64_t CurrentWorldId = World ? World->GetUniqueID() : 0;

    if (bHasBegunPlay &&
        (!bOwnerPlaying || BegunPlayWorldId != CurrentWorldId))
    {
        RWorld* PreviousWorld =
            Cast<RWorld>(FObjectRegistry::Get().FindInstance(BegunPlayWorldId));
        EndPlayHierarchy(PreviousWorld ? PreviousWorld : World);
    }
    if (!bHasBegunPlay && bOwnerPlaying)
        BeginPlay();

    (void)NewOuter;
}
