#include "Engine/DefaultEngine.h"

#include "Application/SurfaceApplication.h"
#include "Engine/SceneViewportManager.h"
#include "Engine/SceneViewport.h"
#include "GameFramework/Camera.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/World.h"
#include "GameFramework/PlayerUnit.h"
#include "GameFramework/PlayerController.h"
#include "Application/Application.h"
#include "Math/Color.h"
#include "Math/IntRect.h"

#include "RenderCore/ShaderProgramFactory.h"
#include "Renderer/Scene.h"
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

bool FDefaultSceneContent::Initialize(FScene& Scene, FRenderDevice& Device)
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

    if (!VertexBuffer.Create(Device, BufferDesc, Vertices))
    {
        return false;
    }

    FShaderUniformDesc ViewProjectionDesc;
    // The current Slang lowering flattens cbuffer members into suffixed parameter names.
    ViewProjectionDesc.Name = "u_viewProjection_0";
    if (!ViewProjectionUniform.Create(ViewProjectionDesc))
    {
        VertexBuffer.Destroy();
        return false;
    }

    FScenePrimitive Primitive;
    Primitive.VertexBuffer = &VertexBuffer;
    Primitive.ViewProjectionUniform = &ViewProjectionUniform;
    Primitive.VertexCount = 3;
    Primitive.PipelineState.CullMode = ERHICullMode::None;
    Primitive.PipelineState.bDepthTest = false;
    Primitive.PipelineState.bDepthWrite = false;
    Primitive.ShaderSource.VertexSource = DefaultTriangleShader;
    Primitive.ShaderSource.FragmentSource = DefaultTriangleShader;
    Primitive.ShaderSource.VertexEntryPoint = "VSMain";
    Primitive.ShaderSource.FragmentEntryPoint = "PSMain";
    Primitive.ShaderSource.DebugName = "DefaultSceneTriangle";

    PrimitiveId = Scene.AddPrimitive(Primitive);
    return PrimitiveId != 0;
}

void FDefaultSceneContent::Shutdown(FScene& Scene)
{
    if (PrimitiveId != 0)
    {
        Scene.RemovePrimitive(PrimitiveId);
        PrimitiveId = 0;
    }

    VertexBuffer.Destroy();
    ViewProjectionUniform.Destroy();
}

RDefaultEngine::~RDefaultEngine()
{
    if (DefaultSceneContent && GetWorld())
    {
        DefaultSceneContent->Shutdown(GetWorld()->GetScene());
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
    // Release the sample scene's non-owning primitive registration and GPU buffers
    // before the viewport targets and RHI device are torn down.
    if (DefaultSceneContent && GetWorld())
    {
        DefaultSceneContent->Shutdown(GetWorld()->GetScene());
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

void RDefaultEngine::Render(float DeltaSeconds)
{
    if (SceneViewportManager)
        SceneViewportManager->Render(DeltaSeconds, GetShaderProgramFactory());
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
    if (!DefaultSceneContent->Initialize(World->GetScene(), *Device))
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Failed to create the default scene triangle.");
        DefaultSceneContent.Reset();
    }
}
