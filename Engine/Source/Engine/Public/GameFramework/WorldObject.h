#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "WorldObject.generated.h"

class RWorld;
class WComponent;

RCLASS()
class Engine_API WObject : public RObject
{
    GENERATED()

public:
    virtual RWorld* GetWorld() const;
    virtual void BeginPlay();
    virtual void Tick(float DeltaTime);

    void PostConstruct() override;

protected:
    void BeginDestroy() override;
    void OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter) override;

private:
    void RefreshWorldObjectRegistration();

    uint64_t RegisteredWorldId = 0;
};

