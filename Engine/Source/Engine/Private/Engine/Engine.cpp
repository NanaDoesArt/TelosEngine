#include "Engine/Engine.h"
#include "GameFramework/WorldObject.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"

REGISTER_OBJECT_CLASS(REngine)
REGISTER_OBJECT_CLASS(WObject)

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
    FSurfaceApplication& Application = FSurfaceApplication::Get();
    Application.Tick();

    // Surface owns the pending queue. Drain it every frame and forward each event
    // through the engine extension point so an unhandled event cannot accumulate.
    TArray<FApplicationEvent> Events;
    Application.DrainEvents(Events);
    for (const FApplicationEvent& Event : Events)
    {
        OnApplicationEvent(Event);
    }

    if (Application.IsExitRequested())
    {
        RequestExit();
    }
}

void REngine::OnApplicationEvent(const FApplicationEvent&)
{
}
