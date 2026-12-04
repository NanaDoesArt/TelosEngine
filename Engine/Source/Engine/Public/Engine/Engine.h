#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "Archive.h"
#include "Delegates/Delegate.h"
#include "Engine/FrameTime.h"


class FSurfaceApplication;

class REngine: public RObject
{
    RCLASS(REngine)
public:
    //RObject Interface begin.
    Engine_API virtual void Serialize(FArchive& Ar) override;
    //RObject Interface end.
    
    Engine_API virtual void Init();
    Engine_API virtual void Start();
    Engine_API virtual void Shutdown();
    Engine_API virtual void Tick(const FFrameTime& FrameTime);

    // Access the Surface application owned by this engine instance.
    Engine_API FSurfaceApplication& GetSurfaceApplication();
public:
    DECLARE_EVENT(REngine, FOnExitRequested);
    FOnExitRequested OnExitRequested;
    void RequestExit() { OnExitRequested.Broadcast(); }
};
extern Engine_API class REngine* GEngine;
