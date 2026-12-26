#include "GameFramework/Components/Component.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "GameFramework/Components/SceneComponent.h"

void WComponent::PostConstruct()
{
    FThreadContext::CheckGameThread("WComponent::PostConstruct");
    WObject::PostConstruct();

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

void WComponent::RefreshRegistration()
{
    FThreadContext::CheckGameThread("WComponent::RefreshRegistration");
    if (!bPostConstructed)
        return;

    RWorld* CurrentWorld = GetWorld();
    if (RegisteredWorld == CurrentWorld)
        return;

    UnregisterComponent();
    if (!CurrentWorld)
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
    WObject::BeginDestroy();
}

void WComponent::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    FThreadContext::CheckGameThread("WComponent::OnOuterChanged");
    WObject::OnOuterChanged(PreviousOuter, NewOuter);
    RefreshRegistration();
}
