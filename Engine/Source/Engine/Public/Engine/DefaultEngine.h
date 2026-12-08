#pragma once
#include "Engine.h"

class RDefaultEngine : public REngine
{
    RCLASS(RDefaultEngine)
public:
    Engine_API virtual void Init() override;
    Engine_API virtual void Shutdown() override;
    Engine_API virtual void Start() override;
    Engine_API virtual void Tick(const FFrameTime& FrameTime) override;
    Engine_API virtual void Serialize(FArchive& Ar) override;
    
private:    
    Engine_API virtual void CreateDefaultEngineWindow();
};
