#include "GameFramework/Components/Component.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"

void WComponent::PostConstruct()
{
    FThreadContext::CheckGameThread("WComponent::PostConstruct");
    WObject::PostConstruct();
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

    // Components created or reparented after their World has begun play only start
    // after registration has completed, so their OnRegister state is available.
    if (CurrentWorld && CurrentWorld->HasBegunPlay())
        BeginPlay();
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
