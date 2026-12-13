#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "WorldObject.generated.h"

RCLASS()
class Engine_API WObject : public RObject
{
    GENERATED()

public:
    virtual void BeginPlay() {}
    virtual void Tick(float DeltaTime) {}
};
