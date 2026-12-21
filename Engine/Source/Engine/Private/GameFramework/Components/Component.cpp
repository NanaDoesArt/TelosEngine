#include "GameFramework/Components/Component.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"

void WComponent::PostConstruct()
{
    FThreadContext::CheckGameThread("WComponent::PostConstruct");
    WObject::PostConstruct();
    bPostConstructed = true;
    RefreshRegistration();

    // Components created after their World has begun play start only after OnRegister.
    if (RegisteredWorld && RegisteredWorld->HasBegunPlay())
        BeginPlay();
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

    if (RegisteredWorld && RegisteredWorld->HasBegunPlay())
        BeginPlay();
}
