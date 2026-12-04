#pragma once
#include <EngineAPI.h>
#include "Engine/Engine.h"
#include "Engine/DefaultEngine.h"
#include "HAL/Platform.h"

class IEngineLoop
{
public:

    virtual int32 Init() = 0;

    virtual void Tick() = 0;
    
};
