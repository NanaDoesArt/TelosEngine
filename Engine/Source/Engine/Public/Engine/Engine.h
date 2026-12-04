#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "Archive.h"

class IEngineLoop;

class REngine: public RObject
{
    RCLASS(REngine)
public:
    
    //RObject Interface
    Engine_API virtual void Serialize(FArchive& Ar) override;
    
    Engine_API virtual void Init(IEngineLoop* InEngineLoop);
    Engine_API virtual void Start();
    Engine_API virtual void Shutdown();
    
    Engine_API virtual void Tick(float DeltaSeconds);
    
public:
    class IEngineLoop* EngineLoop = nullptr;
};

extern Engine_API class REngine* GEngine;
