#include "GameFramework/Components/Component.h"

#include "GameFramework/World.h"

void WComponent::PostConstruct()
{
    WObject::PostConstruct();
    bPostConstructed = true;
    RefreshRegistration();
}

void WComponent::RefreshRegistration()
{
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
    if (!RegisteredWorld)
        return;

    // Keep RegisteredWorld available during the callback so derived components
    // can remove their scene/physics state from the correct owning World.
    OnUnregister();
    RegisteredWorld = nullptr;
}

void WComponent::BeginDestroy()
{
    UnregisterComponent();
    WObject::BeginDestroy();
}

void WComponent::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    WObject::OnOuterChanged(PreviousOuter, NewOuter);
    RefreshRegistration();
}
