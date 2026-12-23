#include "RenderTestScene.h"

#include "Application/SurfaceApplication.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerUnit.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/World.h"
#include "Logging/Log.h"
#include "Math/Math.h"
#include "Object/Object.h"
#include "RenderCore/RenderDevice.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Window/SurfaceWindow.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace
{
    struct FRenderTestReferenceVertex
    {
        float Position[3];
        float Color[4];
    };

    constexpr const char* ReferenceTriangleVertexShader = R"(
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

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    output.Position = mul(float4(input.Position, 1.0), u_viewProjection);
    output.Color = input.Color;
    return output;
}
)";

    constexpr const char* ReferenceTriangleFragmentShader = R"(
struct FragmentInput
{
    float4 Position : SV_Position;
    float4 Color : COLOR0;
};

[shader("fragment")]
float4 PSMain(FragmentInput input) : SV_Target0
{
    return input.Color;
}
)";

    RStaticMesh* CreateReferenceTriangleMesh(
        FRenderDevice& Device,
        RObject* Outer,
        const FRenderTestReferenceVertex* Vertices,
        uint32_t VertexCount)
    {
        FRenderVertexLayout Layout;
        Layout.Stride = static_cast<uint16_t>(sizeof(FRenderTestReferenceVertex));
        Layout.AttributeCount = 2;
        Layout.Attributes[0] = {
            ERenderVertexElement::Position, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FRenderTestReferenceVertex, Position))
        };
        Layout.Attributes[1] = {
            ERenderVertexElement::Color0, ERenderVertexFormat::Float4,
            static_cast<uint16_t>(offsetof(FRenderTestReferenceVertex, Color))
        };

        RStaticMesh* Mesh = NewObject<RStaticMesh>(Outer);
        if (!Mesh
            || !Mesh->CreateVertexBuffer(
                Device, Layout, Vertices, VertexCount, "RenderTestReferenceTriangle"))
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

    bool SpawnReferenceTriangle(RWorld& World, FRenderDevice& Device)
    {
        constexpr FRenderTestReferenceVertex Vertices[] =
        {
            {{ 5.0f, -2.5f, -1.5f }, { 1.0f, 0.2f, 0.2f, 1.0f }},
            {{ 5.0f,  2.5f, -1.5f }, { 0.2f, 1.0f, 0.2f, 1.0f }},
            {{ 5.0f,  0.0f,  2.0f }, { 0.2f, 0.4f, 1.0f, 1.0f }}
        };

        RStaticMesh* Mesh = CreateReferenceTriangleMesh(
            Device, &World, Vertices,
            static_cast<uint32_t>(sizeof(Vertices) / sizeof(Vertices[0])));
        if (!Mesh)
            return false;

        WObject* TriangleObject = World.SpawnObject<WObject>();
        if (!TriangleObject)
            return false;

        WStaticMeshComponent* MeshComponent =
            NewObject<WStaticMeshComponent>(TriangleObject);
        if (!MeshComponent)
        {
            Destroy(TriangleObject);
            return false;
        }

        if (!MeshComponent->SetViewProjectionUniformName("u_viewProjection"))
        {
            Destroy(TriangleObject);
            return false;
        }

        FShaderProgramSourceDesc ShaderSource;
        ShaderSource.VertexSource = ReferenceTriangleVertexShader;
        ShaderSource.FragmentSource = ReferenceTriangleFragmentShader;
        ShaderSource.VertexEntryPoint = "VSMain";
        ShaderSource.FragmentEntryPoint = "PSMain";
        ShaderSource.DebugName = "RenderTestReferenceTriangle";
        MeshComponent->SetShaderSource(ShaderSource);

        FRenderPipelineState PipelineState;
        PipelineState.CullMode = ERenderCullMode::None;
        PipelineState.bDepthTest = false;
        PipelineState.bDepthWrite = false;
        MeshComponent->SetPipelineState(PipelineState);

        if (!MeshComponent->SetStaticMesh(Mesh))
        {
            Destroy(TriangleObject);
            return false;
        }

        return true;
    }
}

bool CreateRenderTestScene(RWorld& World, FRenderDevice& Device)
{
    WPlayerUnit* PlayerUnit = World.SpawnObject<WPlayerUnit>();
    if (!PlayerUnit)
        return false;

    WCameraComponent* Camera = NewObject<WCameraComponent>(PlayerUnit);
    WPlayerController* PlayerController = World.SpawnObject<WPlayerController>();
    if (!Camera || !PlayerController)
        return false;

    PlayerController->Possess(PlayerUnit);

    const TArray<TSharedRef<SurfaceWindow>>& Windows =
        FSurfaceApplication::Get().GetWindows();
    if (Windows.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Cannot bind the free-fly controller: no Surface window exists.");
        return false;
    }
    PlayerController->SetInputWindowId(Windows[0]->GetWindowId());

    return SpawnReferenceTriangle(World, Device);
}
