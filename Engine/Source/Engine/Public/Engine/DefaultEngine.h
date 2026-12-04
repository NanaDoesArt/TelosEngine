#pragma once
#include "Engine.h"

class RDefaultEngine : public REngine
{
    RCLASS(RDefaultEngine)
public:
    Engine_API virtual void Init(IEngineLoop* InEngineLoop) override;
    Engine_API virtual void Shutdown() override;
    Engine_API virtual void Start() override;
    Engine_API virtual void Tick(float DeltaSeconds) override;
    Engine_API virtual void Serialize(FArchive& Ar) override;
    
};
