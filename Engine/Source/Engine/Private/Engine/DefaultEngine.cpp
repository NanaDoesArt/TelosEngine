#include "Engine/DefaultEngine.h"

#include "Application/SurfaceApplication.h"
#include "Engine/SceneViewportManager.h"
#include "GameFramework/Camera.h"
#include "GameFramework/World.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "RHI/RHIDevice.h"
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
struct FViewProjectionParameters
{
    float4x4 u_viewProjection;
};

ConstantBuffer<FViewProjectionParameters> ViewProjectionBuffer;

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

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    // Diagnostic: bypass camera and uniform data to isolate vertex inputs and rasterization.
    output.Position = float4(input.Position.y, input.Position.z, 0.0, 1.0);
    output.Color = input.Color;
    return output;
}

[shader("fragment")]
float4 PSMain(VertexOutput input) : SV_Target0
{
    return input.Color;
}
)";
}

bool FDefaultSceneContent::Initialize(FScene& Scene, IRHIDevice& Device)
{
    const FDefaultTriangleVertex Vertices[] =
    {
        {{ 5.0f, -1.1f, -0.8f }, { 1.0f, 0.2f, 0.2f, 1.0f }},
        {{ 5.0f,  1.1f, -0.8f }, { 0.2f, 1.0f, 0.2f, 1.0f }},
        {{ 5.0f,  0.0f,  1.1f }, { 0.2f, 0.4f, 1.0f, 1.0f }}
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

    FScenePrimitive Primitive;
    Primitive.VertexBuffer = &VertexBuffer;
    Primitive.VertexCount = 3;
    Primitive.PipelineState.CullMode = ERHICullMode::None;
    Primitive.PipelineState.bDepthTest = false;
    Primitive.PipelineState.bDepthWrite = false;
    Primitive.ShaderSource.VertexSource = DefaultTriangleShader;
    Primitive.ShaderSource.FragmentSource = DefaultTriangleShader;
    Primitive.ShaderSource.VertexEntryPoint = "VSMain";
    Primitive.ShaderSource.FragmentEntryPoint = "PSMain";
    Primitive.ShaderSource.DebugName = "DefaultSceneTriangle";

    FRHIUniformDesc ViewProjectionDesc;
    ViewProjectionDesc.Name = "u_viewProjection_0";
    ViewProjectionDesc.Type = ERHIUniformType::Mat4;
    ViewProjectionDesc.Count = 1;
    if (!ViewProjectionUniform.Create(Device, ViewProjectionDesc))
    {
        VertexBuffer.Destroy();
        return false;
    }

    Primitive.ViewProjectionUniform = &ViewProjectionUniform;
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

    // Scene viewports reference the window render target and the RHI pass; release them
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

    SceneViewportManager = MakeShared<FSceneViewportManager>();

    int32 FramebufferWidth = 0;
    int32 FramebufferHeight = 0;
    MainWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);
    if (FramebufferWidth <= 0 || FramebufferHeight <= 0)
    {
        FramebufferWidth = WindowWidthValue;
        FramebufferHeight = WindowHeightValue;
    }

    FSurfaceViewportDefinition MainViewportDefinition;
    MainViewportDefinition.DebugName = "MainSceneViewport";
    MainViewportDefinition.Rect = FIntRect(
        0,
        0,
        FramebufferWidth,
        FramebufferHeight);
    MainViewportDefinition.ClearColor = FLinearColor(0.07f, 0.09f, 0.12f, 1.0f);
    MainViewportDefinition.bFillSurface = true;
    MainViewportDefinition.SortOrder = 10;

    if (!SceneViewportManager->CreateViewport(
            *MainWindow,
            MainViewportDefinition).IsValid())
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Failed to create the main scene viewport.");
        return;
    }

    RWorld* World = GetWorld();
    if (!World)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Cannot create default scene content without a world.");
        return;
    }

    // The default world needs a camera and one small primitive so the normal
    // Surface -> scene viewport -> SceneRenderer path exercises shader creation.
    if (!NewObject<WCamera>(World))
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Failed to create the default scene camera.");
        return;
    }

    IRHIDevice* Device = MainWindow->GetRenderDevice();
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
