#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "Component.generated.h"

RCLASS()
class Engine_API WComponent : public WObject
{
    GENERATED()
public:
    WObject* GetOwner() const { return GetTypedOuter<WObject>(); }
};
