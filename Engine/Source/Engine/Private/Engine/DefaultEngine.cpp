#include "Engine/DefaultEngine.h"

#include "Application/SurfaceApplication.h"
#include "Engine/SceneViewportManager.h"
#include "Engine/SceneViewport.h"
#include "GameFramework/Camera.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/Components/PrimitiveComponent.h"
#include "GameFramework/World.h"
#include "GameFramework/PlayerUnit.h"
#include "GameFramework/PlayerController.h"
#include "Application/Application.h"
#include "Math/Color.h"
#include "Math/IntRect.h"

#include "RenderCore/ShaderProgramFactory.h"
#include "Window/SurfaceWindow.h"

#include <cstddef>

namespace
{
    struct FDefaultTriangleVertex
    {
        float Position[3];
        float Color[4];
    };

    const char* DefaultTriangleShader = R"(
cbuffer ViewParameters
{
    float4x4 u_viewProjection;
};

struct VertexInput
{
    float3 Position : POSITION;
    float4 Color : COLOR0;
};

struct VertexOutput
{
    float4 Position : SV_Position;
    float4 Color : COLOR0;
};

struct FragmentInput
{
    float4 Color : COLOR0;
};

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    output.Position = mul(float4(input.Position, 1.0), u_viewProjection);
    output.Color = input.Color;
    return output;
}

[shader("fragment")]
float4 PSMain(FragmentInput input) : SV_Target0
{
    return input.Color;
}
)";
}

bool FDefaultSceneContent::Initialize(WObject& Owner, FRenderDevice& Device)
{
    const FDefaultTriangleVertex Vertices[] =
    {
        {{ 5.0f, -2.5f, -1.5f }, { 1.0f, 0.2f, 0.2f, 1.0f }},
        {{ 5.0f,  2.5f, -1.5f }, { 0.2f, 1.0f, 0.2f, 1.0f }},
        {{ 5.0f,  0.0f,  2.0f }, { 0.2f, 0.4f, 1.0f, 1.0f }}
    };

    FRHIVertexBufferDesc BufferDesc;
    BufferDesc.Size = static_cast<uint32_t>(sizeof(Vertices));
    BufferDesc.DebugName = "DefaultSceneTriangle";
    BufferDesc.Layout.Stride = static_cast<uint16_t>(sizeof(FDefaultTriangleVertex));
    BufferDesc.Layout.AttributeCount = 2;
    BufferDesc.Layout.Attributes[0] = {
        ERHIVertexElement::Position, ERHIVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FDefaultTriangleVertex, Position))
    };
    BufferDesc.Layout.Attributes[1] = {
        ERHIVertexElement::Color0, ERHIVertexFormat::Float4,
        static_cast<uint16_t>(offsetof(FDefaultTriangleVertex, Color))
    };

    PrimitiveComponent = NewObject<WPrimitiveComponent>(&Owner);
    if (!PrimitiveComponent)
        return false;

    if (!PrimitiveComponent->CreateVertexBuffer(Device, BufferDesc, Vertices))
    {
        Destroy(PrimitiveComponent);
        PrimitiveComponent = nullptr;
        return false;
    }

    FShaderUniformDesc ViewProjectionDesc;
    // Current Slang lowering flattens cbuffer members into suffixed parameter names.
    ViewProjectionDesc.Name = "u_viewProjection_0";
    if (!ViewProjectionUniform.Create(ViewProjectionDesc))
    {
        Destroy(PrimitiveComponent);
        PrimitiveComponent = nullptr;
        return false;
    }

    PrimitiveComponent->SetViewProjectionUniform(&ViewProjectionUniform);
    PrimitiveComponent->SetGeometryRange(3);

    FRHIPipelineState PipelineState;
    PipelineState.CullMode = ERHICullMode::None;
    PipelineState.bDepthTest = false;
    PipelineState.bDepthWrite = false;
    PrimitiveComponent->SetPipelineState(PipelineState);

    FShaderProgramSourceDesc ShaderSource;
    ShaderSource.VertexSource = DefaultTriangleShader;
    ShaderSource.FragmentSource = DefaultTriangleShader;
    ShaderSource.VertexEntryPoint = "VSMain";
    ShaderSource.FragmentEntryPoint = "PSMain";
    ShaderSource.DebugName = "DefaultSceneTriangle";
    PrimitiveComponent->SetShaderSource(ShaderSource);

    return true;
}

void FDefaultSceneContent::Shutdown()
{
    // The engine asks RWorld to synchronize immediately after this helper destroys
    // the component, removing its non-owning scene registration before buffer release.
    if (PrimitiveComponent)
    {
        Destroy(PrimitiveComponent);
        PrimitiveComponent = nullptr;
    }

    ViewProjectionUniform.Destroy();
}

RDefaultEngine::~RDefaultEngine()
{
    if (DefaultSceneContent)
    {
        DefaultSceneContent->Shutdown();
        if (RWorld* World = GetWorld())
            World->SyncScenePrimitives();
    }
    DefaultSceneContent.Reset();
    SceneViewportManager.Reset();
}

void RDefaultEngine::Init()
{
    Super::Init();

    CreateDefaultEngineWindow();

    TELOS_LOG(LogCore, Info, "[DefaultEngine] DefaultEngine Class is being initialized!");
}

void RDefaultEngine::Shutdown()
{
    // Release the sample component and its owned buffers before world/device teardown.
    if (DefaultSceneContent)
    {
        DefaultSceneContent->Shutdown();
        if (RWorld* World = GetWorld())
            World->SyncScenePrimitives();
    }
    DefaultSceneContent.Reset();

    // Scene viewports own offscreen targets and Surface texture layers; release them
    // before Surface tears down windows and the render device.
    SceneViewportManager.Reset();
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

void RDefaultEngine::PrepareRender(float DeltaSeconds)
{
    if (SceneViewportManager)
        SceneViewportManager->PrepareRender(DeltaSeconds);
}

FRenderThread::FCommand RDefaultEngine::CreateRenderCommand(float)
{
    // Capture renderer-owned state on the Game Thread. The Render Thread command
    // must not call back into REngine or dereference a gameplay object.
    TSharedPtr<FSceneViewportManager> ViewportManager = SceneViewportManager;
    IShaderProgramFactory* ShaderPrograms = GetShaderProgramFactory();

    return [ViewportManager = eastl::move(ViewportManager), ShaderPrograms]()
    {
        if (ViewportManager)
            ViewportManager->RenderPrepared(ShaderPrograms);
    };
}

void RDefaultEngine::Serialize(FArchive& Ar)
{
    REngine::Serialize(Ar);
}

void RDefaultEngine::CreateDefaultEngineWindow()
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
    if (!GetRenderDevice())
    {
        TELOS_LOG(LogCore, Error,
            "[DefaultEngine] Engine has no initialized render device; aborting engine startup.");
        RequestExit();
        return;
    }

    SceneViewportManager = MakeShared<FSceneViewportManager>();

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

    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* ShaderPrograms = GetShaderProgramFactory();
    if (!Device || !ShaderPrograms
        || !SceneViewportManager->CreateViewport(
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

    RWorld* World = GetWorld();
    if (!World)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Cannot create default scene content without a world.");
        return;
    }

    // Spawn a controllable unit with an attached camera and a player controller.
    // WASD moves, Q/E moves vertically, and mouse movement controls the view.
    WPlayerUnit* PlayerUnit = NewObject<WPlayerUnit>(World);
    if (!PlayerUnit)
    {
        TELOS_LOG(LogCore, Warning, "[DefaultEngine] Failed to create the default player unit.");
        return;
    }

    WCameraComponent* Camera = NewObject<WCameraComponent>(PlayerUnit);
    WPlayerController* PlayerController = NewObject<WPlayerController>(World);
    if (!Camera || !PlayerController)
    {
        TELOS_LOG(LogCore, Warning, "[DefaultEngine] Failed to create the default player camera or controller.");
        return;
    }
    PlayerController->Possess(PlayerUnit);
    PlayerController->SetInputWindowId(MainWindow->GetWindowId());

    Device = GetRenderDevice();
    if (!Device)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Cannot create default scene content without an RHI device.");
        return;
    }

    DefaultSceneContent = MakeUnique<FDefaultSceneContent>();
    if (!DefaultSceneContent->Initialize(*PlayerUnit, *Device))
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Failed to create the default scene triangle.");
        DefaultSceneContent.Reset();
    }
}
