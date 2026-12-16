#pragma once

#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "GameRule.generated.h"

// A world-owned gameplay policy object. Projects derive from this type to define
// rules for an individual world (mode, scoring, spawning, win/loss conditions, etc.).
RCLASS(Abstract)
class Engine_API WGameRule : public WObject
{
    GENERATED()
public:
    virtual void EndPlay() {}
};
