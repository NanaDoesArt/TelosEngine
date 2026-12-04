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

}
