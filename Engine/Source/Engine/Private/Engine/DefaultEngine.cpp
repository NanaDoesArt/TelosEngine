#include "Engine/DefaultEngine.h"

void RDefaultEngine::Init(IEngineLoop* InEngineLoop)
{
    Super::Init(InEngineLoop);
    TELOS_LOG(LogCore, Info, "[DefaultEngine] DefaultEngine Class is being initialized!");
}

void RDefaultEngine::Shutdown()
{
    REngine::Shutdown();
}

void RDefaultEngine::Start()
{
    REngine::Start();
}

void RDefaultEngine::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
}

void RDefaultEngine::Serialize(FArchive& Ar)
{
    REngine::Serialize(Ar);
}
