#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "WorldObject.generated.h"

class RWorld;

RCLASS()
class Engine_API WObject : public RObject
{
    GENERATED()

public:
    // Resolves the owning world through this object's Outer chain. Returns nullptr
    // when the object is not currently contained by a world.
    Engine_API virtual RWorld* GetWorld() const;

    virtual void BeginPlay() {}
    virtual void Tick(float DeltaTime) {}
};
