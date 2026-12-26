#pragma once

#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"

#include "Component.generated.h"

#include <type_traits>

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


// Defined after WComponent is complete so the template can enforce the component type.
template <typename TComponent>
TComponent* WObject::CreateComponent()
{
    static_assert(std::is_base_of_v<WComponent, TComponent>,
        "CreateComponent requires a WComponent-derived type.");
    return NewObject<TComponent>(this);
}
