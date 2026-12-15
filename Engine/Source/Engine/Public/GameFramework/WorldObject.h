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

};

RCLASS()
class Engine_API WComponent : public WObject
{
    GENERATED()

public:
    WObject* GetOwner() const { return GetTypedOuter<WObject>(); }
};
