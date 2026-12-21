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

    // Reused by BeginPlay/Tick to snapshot child IDs without allocating a temporary
    // array for every actor on every frame. Each object owns its own scratch storage.
    TArray<uint64_t> ChildObjectSnapshot;
    uint64_t RegisteredWorldId = 0;
    uint64_t BegunPlayWorldId = 0;
    bool bHasBegunPlay = false;
};

