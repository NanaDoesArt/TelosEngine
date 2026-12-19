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
    TSharedPtr<FVertexBuffer> VertexBufferOwner;
    TSharedPtr<FIndexBuffer> IndexBufferOwner;
    FVertexBuffer* VertexBuffer = nullptr;
    FIndexBuffer* IndexBuffer = nullptr;
    FShaderProgram* Program = nullptr;
    FShaderProgramSourceDesc ShaderSource;

    FShaderUniform* ViewProjectionUniform = nullptr;
    FShaderUniform* WorldTransformUniform = nullptr;
    FShaderUniform* BaseColorSampler = nullptr;
    FTexture* BaseColorTexture = nullptr;

    FRenderPipelineState PipelineState;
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
        const FRenderVertexBufferDesc& Desc,
        const void* InitialData);
    bool CreateIndexBuffer(
        FRenderDevice& Device,
        const FRenderIndexBufferDesc& Desc,
        const void* InitialData);

    void SetVertexBuffer(FVertexBuffer* Buffer);
    void SetIndexBuffer(FIndexBuffer* Buffer);
    void SetProgram(FShaderProgram* Program);
    void SetShaderSource(const FShaderProgramSourceDesc& Source);
    void SetViewProjectionUniform(FShaderUniform* Uniform);
    bool SetViewProjectionUniformName(const char* UniformName);
    void SetWorldTransformUniform(FShaderUniform* Uniform);
    void SetBaseColor(FShaderUniform* Sampler, FTexture* Texture);
    void SetPipelineState(const FRenderPipelineState& State);
    void SetGeometryRange(uint32_t InVertexCount, uint32_t InFirstVertex = 0);
    void SetIndexedGeometryRange(uint32_t InIndexCount, uint32_t InFirstIndex = 0);
    void SetWorldTransform(const float* Matrix);
    void SetBounds(const FVector3f& Center, float Radius);
    void SetVisibilityMask(uint32_t Mask);
    void SetVisible(bool bInVisible);

    const FPrimitiveComponentRenderData& GetRenderData() const { return RenderData; }

protected:
    void OnRegister() override;
    void OnUnregister() override;

    // Replaces the component's geometry with buffers owned by a shared mesh
    // asset. The component keeps the shared owners alive for the render scene.
    void SetMeshGeometry(
        const TSharedPtr<FVertexBuffer>& InVertexBuffer,
        const TSharedPtr<FIndexBuffer>& InIndexBuffer,
        uint32_t InVertexCount,
        uint32_t InIndexCount);

    void MarkRenderStateDirty();
    void MarkRenderTransformDirty();

private:
    FPrimitiveComponentRenderData RenderData;
    TSharedPtr<FVertexBuffer> OwnedVertexBuffer;
    TSharedPtr<FIndexBuffer> OwnedIndexBuffer;
    FShaderUniform OwnedViewProjectionUniform;
};
