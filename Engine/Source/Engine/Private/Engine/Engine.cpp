#include "Engine/Engine.h"

void REngine::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
}

void REngine::Init(IEngineLoop* InEngineLoop)
{
    EngineLoop = InEngineLoop;
}

void REngine::Start()
{
}

void REngine::Shutdown()
{
}

void REngine::Tick(float DeltaSeconds)
{
    // Per-frame diagnostics are trace-level: at the default Info verbosity this is filtered,
    // so a running game does not write one line per frame.
    TELOS_LOG(LogCore, Trace, "[Engine] Engine Ticking...");
}
