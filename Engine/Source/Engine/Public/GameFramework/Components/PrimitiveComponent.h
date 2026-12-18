#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/Component.h"
#include "Math/Math.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Templates/SmartPointer.h"

#include "PrimitiveComponent.generated.h"

// Engine-side render description. It uses RenderCore resources, but deliberately
// does not expose Renderer::FScenePrimitive through the public Engine API.
struct FPrimitiveComponentRenderData
{
    FVertexBuffer* VertexBuffer = nullptr;
    FIndexBuffer* IndexBuffer = nullptr;
    FShaderProgram* Program = nullptr;
    FShaderProgramSourceDesc ShaderSource;

    FShaderUniform* ViewProjectionUniform = nullptr;
    FShaderUniform* WorldTransformUniform = nullptr;
    FShaderUniform* BaseColorSampler = nullptr;
    FTexture* BaseColorTexture = nullptr;

    FRHIPipelineState PipelineState;
    float WorldTransform[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    uint32_t FirstVertex = 0;
    uint32_t FirstIndex = 0;
    float BoundsCenter[3] = { 0.0f, 0.0f, 0.0f };
    float BoundsRadius = 0.0f;
    uint32_t VisibilityMask = 0xffffffffu;
    bool bHasBounds = false;
    bool bVisible = true;
};

// A low-level renderable component for geometry backed by RenderCore resources.
// The component owns buffers created through its Create* methods; resources passed
// to Set*Buffer remain externally owned and must outlive this component's use.
RCLASS()
class Engine_API WPrimitiveComponent : public WComponent
{
    GENERATED()

public:
    bool CreateVertexBuffer(
        FRenderDevice& Device,
        const FRHIVertexBufferDesc& Desc,
        const void* InitialData)
    {
        TUniquePtr<FVertexBuffer> Buffer = MakeUnique<FVertexBuffer>();
        if (!Buffer->Create(Device, Desc, InitialData))
            return false;

        OwnedVertexBuffer = eastl::move(Buffer);
        RenderData.VertexBuffer = OwnedVertexBuffer.Get();
        return true;
    }

    bool CreateIndexBuffer(
        FRenderDevice& Device,
        const FRHIIndexBufferDesc& Desc,
        const void* InitialData)
    {
        TUniquePtr<FIndexBuffer> Buffer = MakeUnique<FIndexBuffer>();
        if (!Buffer->Create(Device, Desc, InitialData))
            return false;

        OwnedIndexBuffer = eastl::move(Buffer);
        RenderData.IndexBuffer = OwnedIndexBuffer.Get();
        return true;
    }

    void SetVertexBuffer(FVertexBuffer* Buffer)
    {
        if (OwnedVertexBuffer.Get() != Buffer)
            OwnedVertexBuffer.Reset();
        RenderData.VertexBuffer = Buffer;
    }

    void SetIndexBuffer(FIndexBuffer* Buffer)
    {
        if (OwnedIndexBuffer.Get() != Buffer)
            OwnedIndexBuffer.Reset();
        RenderData.IndexBuffer = Buffer;
    }

    void SetProgram(FShaderProgram* Program) { RenderData.Program = Program; }
    void SetShaderSource(const FShaderProgramSourceDesc& Source) { RenderData.ShaderSource = Source; }
    void SetViewProjectionUniform(FShaderUniform* Uniform) { RenderData.ViewProjectionUniform = Uniform; }
    void SetWorldTransformUniform(FShaderUniform* Uniform) { RenderData.WorldTransformUniform = Uniform; }
    void SetBaseColor(FShaderUniform* Sampler, FTexture* Texture)
    {
        RenderData.BaseColorSampler = Sampler;
        RenderData.BaseColorTexture = Texture;
    }

    void SetPipelineState(const FRHIPipelineState& State) { RenderData.PipelineState = State; }

    void SetGeometryRange(uint32_t InVertexCount, uint32_t InFirstVertex = 0)
    {
        RenderData.VertexCount = InVertexCount;
        RenderData.FirstVertex = InFirstVertex;
        RenderData.IndexCount = 0;
        RenderData.FirstIndex = 0;
    }

    void SetIndexedGeometryRange(uint32_t InIndexCount, uint32_t InFirstIndex = 0)
    {
        RenderData.IndexCount = InIndexCount;
        RenderData.FirstIndex = InFirstIndex;
    }

    void SetWorldTransform(const float* Matrix)
    {
        if (!Matrix)
            return;
        for (uint32_t Index = 0; Index < 16; ++Index)
            RenderData.WorldTransform[Index] = Matrix[Index];
    }

    void SetBounds(const FVector3f& Center, float Radius)
    {
        RenderData.BoundsCenter[0] = Center.X;
        RenderData.BoundsCenter[1] = Center.Y;
        RenderData.BoundsCenter[2] = Center.Z;
        RenderData.BoundsRadius = Radius;
        RenderData.bHasBounds = Radius >= 0.0f;
    }

    void SetVisibilityMask(uint32_t Mask) { RenderData.VisibilityMask = Mask; }
    void SetVisible(bool bInVisible) { RenderData.bVisible = bInVisible; }

    FPrimitiveComponentRenderData& GetRenderData() { return RenderData; }
    const FPrimitiveComponentRenderData& GetRenderData() const { return RenderData; }

private:
    FPrimitiveComponentRenderData RenderData;
    TUniquePtr<FVertexBuffer> OwnedVertexBuffer;
    TUniquePtr<FIndexBuffer> OwnedIndexBuffer;
};
