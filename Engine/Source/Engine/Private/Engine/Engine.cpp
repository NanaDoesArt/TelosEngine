#include "Engine/Engine.h"

#include "Application/SurfaceApplication.h"

void REngine::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
}

void REngine::Init()
{
    FSurfaceApplication::Create();
    GetSurfaceApplication().Initialize();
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
    FSurfaceApplication& SurfaceApplication = GetSurfaceApplication();
    SurfaceApplication.Tick();

    if (SurfaceApplication.IsExitRequested())
    {
        RequestExit();
    }
}

FSurfaceApplication& REngine::GetSurfaceApplication()
{
    return FSurfaceApplication::Get();
}
