#include "GameFramework/Components/Component.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Object/Object.h"

WComponent::WComponent()
{
    // Components inherit WObject's implementation but do not own an actor root.
    DoNotCreateDefaultSubobject("RootComponent");
}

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

    WObject* PreviousOwner = Cast<WObject>(PreviousOuter);
    WObject* NewOwner = Cast<WObject>(NewOuter);
    if (PreviousOwner != NewOwner && PreviousOwner)
        PreviousOwner->UnregisterComponent(this);

    WObject::OnOuterChanged(PreviousOuter, NewOuter);

    if (PreviousOwner != NewOwner && NewOwner)
        NewOwner->RegisterComponent(this);

    RefreshRegistration();
}
