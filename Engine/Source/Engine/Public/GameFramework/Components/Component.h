#pragma once

#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"

#include "Component.generated.h"

class RWorld;

RCLASS()
class Engine_API WComponent : public WObject
{
    GENERATED()

public:
    WObject* GetOwner() const { return GetTypedOuter<WObject>(); }

    // Invoked by the object registry after the most-derived component is fully constructed.
    void PostConstruct() override;
    void RefreshRegistration();
    RWorld* GetRegisteredWorld() const { return RegisteredWorld; }

protected:
    void BeginDestroy() override;
    void OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter) override;

    virtual void OnRegister() {}
    virtual void OnUnregister() {}

private:
    void UnregisterComponent();

    RWorld* RegisteredWorld = nullptr;
    bool bPostConstructed = false;
};
