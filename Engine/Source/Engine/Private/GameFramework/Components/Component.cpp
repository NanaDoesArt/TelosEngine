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
    if (!CurrentWorld || !CurrentWorld->IsRuntimeContextReady())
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
