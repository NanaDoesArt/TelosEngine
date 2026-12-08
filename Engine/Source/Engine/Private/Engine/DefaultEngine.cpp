#include "Engine/DefaultEngine.h"

#include "Application/SurfaceApplication.h"
#include "Window/SurfaceWindow.h"
#include "Config/ConfigSystem.h"

REGISTER_OBJECT_CLASS(RDefaultEngine)

void RDefaultEngine::Init()
{
    Super::Init();
    
    CreateDefaultEngineWindow();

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

void RDefaultEngine::CreateDefaultEngineWindow()
{
    FSurfaceWindowDefinition WindowDefinition;
    WindowDefinition.Title = "Telos Engine";

    FConfigSystem& Config = FConfigSystem::Get();

    if (Config.HasValue("Window", "Title"))
    {
        Config.TryGetValue("Window", "Title", WindowDefinition.Title);
    }

    const int32 DefaultWidth = static_cast<int32>(WindowDefinition.ClientSize.X);
    const int32 DefaultHeight = static_cast<int32>(WindowDefinition.ClientSize.Y);
    int32 WindowWidth = DefaultWidth;
    int32 WindowHeight = DefaultHeight;

    if (Config.HasValue("Window", "Width") &&
        !Config.TryGetValue("Window", "Width", WindowWidth))
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Invalid [Window] Width value; using default {}.",
            DefaultWidth);
        WindowWidth = DefaultWidth;
    }

    if (Config.HasValue("Window", "Height") &&
        !Config.TryGetValue("Window", "Height", WindowHeight))
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Invalid [Window] Height value; using default {}.",
            DefaultHeight);
        WindowHeight = DefaultHeight;
    }

    if (WindowWidth <= 0)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] [Window] Width must be positive; using default {}.",
            DefaultWidth);
        WindowWidth = DefaultWidth;
    }

    if (WindowHeight <= 0)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] [Window] Height must be positive; using default {}.",
            DefaultHeight);
        WindowHeight = DefaultHeight;
    }

    WindowDefinition.ClientSize = FVector2D(
        static_cast<float>(WindowWidth),
        static_cast<float>(WindowHeight));

    TSharedRef<SurfaceWindow> MainWindow =
        MakeSharedRef<SurfaceWindow>(WindowDefinition);

    if (!FSurfaceApplication::Get().AddWindow(MainWindow))
    {
        TELOS_LOG(LogCore, Error, "[DefaultEngine] Failed to create the main window.");
        RequestExit();
    }
}
