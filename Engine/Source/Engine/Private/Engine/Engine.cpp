#include "Engine/Engine.h"

#include "Application/SurfaceApplication.h"

void REngine::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
}

void REngine::Init()
{
    FSurfaceApplication::Create();
    FSurfaceApplication::Get().Initialize();
}

void REngine::Start()
{
}

void REngine::Shutdown()
{
    FSurfaceApplication::Destroy();
}

void REngine::Tick(const FFrameTime& FrameTime)
{
    FSurfaceApplication::Get().Tick();

    if (FSurfaceApplication::Get().IsExitRequested())
    {
        RequestExit();
    }
}
