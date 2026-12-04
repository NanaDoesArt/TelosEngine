#include "Engine/DefaultEngine.h"

#include "Application/SurfaceApplication.h"
#include "Window/SurfaceWindow.h"

void RDefaultEngine::Init()
{
    Super::Init();

    TSharedRef<SurfaceWindow> MainWindow = NewSurface(SurfaceWindow)
        .Title("Telos Engine")
        .ClientSize(FVector2D(1280.0f, 720.0f));

    if (!FSurfaceApplication::Get().AddWindow(MainWindow))
    {
        TELOS_LOG(LogCore, Error, "[DefaultEngine] Failed to create the main window.");
        RequestExit();
    }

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

void RDefaultEngine::Tick(const FFrameTime& FrameTime)
{
    Super::Tick(FrameTime);
}

void RDefaultEngine::Serialize(FArchive& Ar)
{
    REngine::Serialize(Ar);
}
