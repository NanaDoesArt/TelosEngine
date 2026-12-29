#include "Engine/DefaultEngine.h"

#include "Application/SurfaceApplication.h"
#include "Engine/SceneViewportManager.h"
#include "GameFramework/World.h"
#include "Engine/SceneViewport.h"
#include "Math/IntRect.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Window/SurfaceWindow.h"


RDefaultEngine::~RDefaultEngine() = default;

void RDefaultEngine::Init()
{
    Super::Init();

    if (!StartupWorldPackage.IsEmpty())
    {
        RWorld* BootstrapWorld = GetWorld();
        if (BootstrapWorld)
            DestroyWorld(BootstrapWorld);

        FString WorldError;
        if (!LoadWorldPackage(
                StartupWorldPackage,
                EWorldContextType::Game,
                GetGameInstance(),
                &WorldError))
        {
            TELOS_LOG(LogCore, Error,
                "[DefaultEngine] Could not load StartupWorldPackage '{}': {}. Creating an empty World.",
                StartupWorldPackage.CStr(), WorldError.CStr());
            CreateWorld(EWorldContextType::Game, GetGameInstance());
        }
    }

    CreateMainEngineWindow();

    TELOS_LOG(LogCore, Info, "[DefaultEngine] DefaultEngine Class is being initialized!");
}

void RDefaultEngine::CreateMainEngineWindow()
{
    FSurfaceWindowDefinition WindowDefinition;
    WindowDefinition.Title = WindowTitle.IsEmpty() ? FString("Telos Engine") : WindowTitle;

    const int32_t WindowWidthValue = WindowWidth > 0 ? WindowWidth : 1280;
    const int32_t WindowHeightValue = WindowHeight > 0 ? WindowHeight : 720;
    if (WindowWidth <= 0)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] WindowWidth must be positive; using default 1280.");
    }
    if (WindowHeight <= 0)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] WindowHeight must be positive; using default 720.");
    }

    WindowDefinition.ClientSize = FVector2D(
        static_cast<float>(WindowWidthValue),
        static_cast<float>(WindowHeightValue));
    WindowDefinition.GameResolution = GetGameResolution();
    if (WindowDefinition.GameResolution.X == 0
        && (GameResolutionWidth != 0 || GameResolutionHeight != 0))
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] GameResolutionWidth and GameResolutionHeight must both be positive; using the drawable size.");
    }
    WindowDefinition.bVSync = VSync;
    WindowDefinition.UpscalingFilter = UpscalingFilter;

    TSharedRef<SurfaceWindow> MainWindow =
        MakeSharedRef<SurfaceWindow>(WindowDefinition);

    if (!FSurfaceApplication::Get().AddWindow(MainWindow))
    {
        TELOS_LOG(LogCore, Error, "[DefaultEngine] Failed to create the main window.");
        RequestExit();
        return;
    }

    // A native window can exist even when its RHI swap chain failed to initialize.
    // Do not continue engine startup with a window that cannot render.
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
    {
        TELOS_LOG(LogCore, Error,
            "[DefaultEngine] Engine has no initialized render device; aborting engine startup.");
        RequestExit();
        return;
    }

    FSceneViewportManager* ViewportManager = GetSceneViewportManager();
    if (!ViewportManager)
    {
        TELOS_LOG(LogCore, Error,
            "[DefaultEngine] Engine has no scene viewport manager; aborting engine startup.");
        RequestExit();
        return;
    }

    int32 FramebufferWidth = 0;
    int32 FramebufferHeight = 0;
    MainWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);
    if (FramebufferWidth <= 0 || FramebufferHeight <= 0)
    {
        FramebufferWidth = WindowWidthValue;
        FramebufferHeight = WindowHeightValue;
    }

    FSceneViewportDefinition MainViewportDefinition;
    MainViewportDefinition.DebugName = "MainSceneViewport";
    MainViewportDefinition.Rect = FIntRect(
        0,
        0,
        FramebufferWidth,
        FramebufferHeight);
    MainViewportDefinition.ClearColor = FLinearColor(0.07f, 0.09f, 0.12f, 1.0f);
    MainViewportDefinition.bFillSurface = true;

    IShaderProgramFactory* ShaderPrograms = GetShaderProgramFactory();
    if (!ShaderPrograms
        || !ViewportManager->CreateViewport(
            *MainWindow,
            MainViewportDefinition,
            *Device,
            *ShaderPrograms,
            GetWorld()).IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[DefaultEngine] Failed to create the main scene viewport; aborting engine startup.");
        RequestExit();
        return;
    }

}
