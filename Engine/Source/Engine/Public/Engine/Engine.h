#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "Archive.h"
#include "Delegates/Delegate.h"
#include "Engine/FrameTime.h"
#include "Engine.generated.h"


struct FApplicationEvent;
struct FShaderProgramCompileDesc;
class FShaderProgram;
class RWorld;

RCLASS()
class REngine: public RObject
{
    GENERATED()
public:
    //RObject Interface begin.
    Engine_API virtual void Serialize(FArchive& Ar) override;
    //RObject Interface end.
    
    Engine_API virtual void Init();
    Engine_API virtual void Start();
    Engine_API virtual void Shutdown();
    Engine_API virtual void Tick(const FFrameTime& FrameTime);

    // Compiles a Slang vertex/fragment pair and creates the corresponding
    // RenderCore program on the Engine-owned RHI device.
    Engine_API bool CreateShaderProgram(
        const FShaderProgramCompileDesc& Desc,
        FShaderProgram& OutProgram);

    RWorld* GetWorld() const { return World; }

    // Receives platform-agnostic input/window events after the platform queue is pumped.
    // Override in a project engine to route them to input, UI, and gameplay systems.
    Engine_API virtual void OnApplicationEvent(const FApplicationEvent& Event);

public:
    DECLARE_EVENT(REngine, FOnExitRequested);
    FOnExitRequested OnExitRequested;
    void RequestExit() { OnExitRequested.Broadcast(); }

private:
    RWorld* World = nullptr; // Owned through the RObject outer hierarchy.
};
extern Engine_API class REngine* GEngine;
