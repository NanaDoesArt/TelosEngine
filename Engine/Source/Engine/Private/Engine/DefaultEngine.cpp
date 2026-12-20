#include "Engine/DefaultEngine.h"

#include "Application/SurfaceApplication.h"
#include "Engine/SceneViewportManager.h"
#include "Engine/SceneViewport.h"
#include "GameFramework/Camera.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerUnit.h"
#include "GameFramework/StaticMesh.h"
#include "GameFramework/World.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Window/SurfaceWindow.h"

#include <algorithm>
#include <cmath>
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

    RStaticMesh* CreateDefaultTriangleMesh(
        FRenderDevice& Device,
        RObject* InOuter,
        const FDefaultTriangleVertex* Vertices,
        uint32_t VertexCount)
    {
        FRenderVertexLayout Layout;
        Layout.Stride = static_cast<uint16_t>(sizeof(FDefaultTriangleVertex));
        Layout.AttributeCount = 2;
        Layout.Attributes[0] = {
            ERenderVertexElement::Position, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FDefaultTriangleVertex, Position))
        };
        Layout.Attributes[1] = {
            ERenderVertexElement::Color0, ERenderVertexFormat::Float4,
            static_cast<uint16_t>(offsetof(FDefaultTriangleVertex, Color))
        };

        RStaticMesh* Mesh = NewObject<RStaticMesh>(InOuter);
        if (!Mesh
            || !Mesh->CreateVertexBuffer(
                Device, Layout, Vertices, VertexCount, "DefaultSceneTriangle"))
        {
            return nullptr;
        }

        FVector3f Center(0.0f, 0.0f, 0.0f);
        for (uint32_t Index = 0; Index < VertexCount; ++Index)
        {
            Center.X += Vertices[Index].Position[0];
            Center.Y += Vertices[Index].Position[1];
            Center.Z += Vertices[Index].Position[2];
        }
        if (VertexCount > 0)
        {
            Center.X /= static_cast<float>(VertexCount);
            Center.Y /= static_cast<float>(VertexCount);
            Center.Z /= static_cast<float>(VertexCount);
        }

        float Radius = 0.0f;
        for (uint32_t Index = 0; Index < VertexCount; ++Index)
        {
            const float DX = Vertices[Index].Position[0] - Center.X;
            const float DY = Vertices[Index].Position[1] - Center.Y;
            const float DZ = Vertices[Index].Position[2] - Center.Z;
            Radius = std::max(Radius, std::sqrt(DX * DX + DY * DY + DZ * DZ));
        }
        Mesh->SetBounds(Center, Radius);
        return Mesh;
    }

    WObject* SpawnDefaultTriangleObject(RWorld& World, FRenderDevice& Device)
    {
        const FDefaultTriangleVertex Vertices[] =
        {
            {{ 5.0f, -2.5f, -1.5f }, { 1.0f, 0.2f, 0.2f, 1.0f }},
            {{ 5.0f,  2.5f, -1.5f }, { 0.2f, 1.0f, 0.2f, 1.0f }},
            {{ 5.0f,  0.0f,  2.0f }, { 0.2f, 0.4f, 1.0f, 1.0f }}
        };

        RStaticMesh* Mesh = CreateDefaultTriangleMesh(
            Device, &World,
            Vertices, static_cast<uint32_t>(sizeof(Vertices) / sizeof(Vertices[0])));
        if (!Mesh)
            return nullptr;

        WObject* TriangleObject = World.SpawnObject<WObject>();
        if (!TriangleObject)
            return nullptr;

        WStaticMeshComponent* MeshComponent =
            NewObject<WStaticMeshComponent>(TriangleObject);
        if (!MeshComponent)
        {
            Destroy(TriangleObject);
            return nullptr;
        }

        if (!MeshComponent->SetViewProjectionUniformName("u_viewProjection"))
        {
            Destroy(TriangleObject);
            return nullptr;
        }

        FShaderProgramSourceDesc ShaderSource;
        ShaderSource.VertexSource = DefaultTriangleShader;
        ShaderSource.FragmentSource = DefaultTriangleShader;
        ShaderSource.VertexEntryPoint = "VSMain";
        ShaderSource.FragmentEntryPoint = "PSMain";
        ShaderSource.DebugName = "DefaultSceneTriangle";
        MeshComponent->SetShaderSource(ShaderSource);

        FRenderPipelineState PipelineState;
        PipelineState.CullMode = ERenderCullMode::None;
        PipelineState.bDepthTest = false;
        PipelineState.bDepthWrite = false;
        MeshComponent->SetPipelineState(PipelineState);

        if (!MeshComponent->SetStaticMesh(Mesh))
        {
            Destroy(TriangleObject);
            return nullptr;
        }

        return TriangleObject;
    }
}

RDefaultEngine::~RDefaultEngine() = default;

void RDefaultEngine::Init()
{
    Super::Init();

    CreateDefaultEngineWindow();

    TELOS_LOG(LogCore, Info, "[DefaultEngine] DefaultEngine Class is being initialized!");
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

    RWorld* World = GetWorld();
    if (!World)
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Cannot create default scene content without a world.");
        return;
    }

    // Spawn a controllable unit with an attached camera and a player controller.
    // WASD moves, Q/E moves vertically, and mouse movement controls the view.
    WPlayerUnit* PlayerUnit = World->SpawnObject<WPlayerUnit>();
    if (!PlayerUnit)
    {
        TELOS_LOG(LogCore, Warning, "[DefaultEngine] Failed to create the default player unit.");
        return;
    }

    WCameraComponent* Camera = NewObject<WCameraComponent>(PlayerUnit);
    WPlayerController* PlayerController = World->SpawnObject<WPlayerController>();
    if (!Camera || !PlayerController)
    {
        TELOS_LOG(LogCore, Warning, "[DefaultEngine] Failed to create the default player camera or controller.");
        return;
    }
    PlayerController->Possess(PlayerUnit);
    PlayerController->SetInputWindowId(MainWindow->GetWindowId());

    // The default triangle is a regular world object with a static mesh component.
    if (!SpawnDefaultTriangleObject(*World, *Device))
    {
        TELOS_LOG(LogCore, Warning,
            "[DefaultEngine] Failed to create the default scene triangle object.");
    }
}
