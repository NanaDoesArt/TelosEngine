#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Math/Math.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/Material.h"
#include "RenderCore/Texture.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Templates/SmartPointer.h"

#include "PrimitiveComponent.generated.h"

// Engine-side render description. It uses RenderCore resources, but deliberately
// does not expose Renderer::FScenePrimitive through the public Engine API.
struct FPrimitiveComponentRenderData
{
    TSharedPtr<FVertexBuffer> VertexBuffer;
    TSharedPtr<FIndexBuffer> IndexBuffer;
    TSharedPtr<FStorageBuffer> IndirectArguments;
    TSharedPtr<FStorageBuffer> TileBounds;
    TSharedPtr<FStorageBuffer> TileCommandSource;
    TSharedPtr<FShaderProgram> TileVisibilityProgram;
    uint32_t IndirectDrawCount = 0;
    TSharedPtr<FShaderProgram> Program;
    TSharedPtr<const FShaderProgramSourceDesc> ShaderSource;
    // Resolved from an authored RMaterial/RMaterialInstance on the Game Thread.
    // The renderer consumes this immutable snapshot without touching assets.
    TSharedPtr<const FMaterial> ResolvedMaterial;

    // Optional non-standard view-projection uniform override. The renderer
    // automatically binds its conventional u_viewProjection semantic when present.
    FShaderUniform ViewProjectionUniformOverride;
    FShaderUniform WorldTransformUniform;
    FShaderUniform BaseColorSampler;
    TSharedPtr<FTexture> BaseColorTexture;

    FRenderPipelineState PipelineState;
    FTransform3f WorldTransform;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    uint32_t FirstVertex = 0;
    uint32_t FirstIndex = 0;
    int32_t VertexOffset = 0;
    // Local-space mesh bounds; transformed into world-space in the scene snapshot.
    float BoundsCenter[3] = { 0.0f, 0.0f, 0.0f };
    float BoundsRadius = 0.0f;
    uint32_t VisibilityMask = 0xffffffffu;
    bool bHasBounds = false;
    bool bVisible = true;
};

// A low-level renderable component for geometry backed by RenderCore resources.
// Shared resource handles remain alive through component state, scene snapshots,
// render-thread updates, and the corresponding GPU frame fences.
RCLASS()
class Engine_API WPrimitiveComponent : public WSceneComponent
{
    GENERATED()

public:
    void Serialize(FArchive& Ar) override;

    bool CreateVertexBuffer(
        FRenderDevice& Device,
        const FRenderVertexBufferDesc& Desc,
        const void* InitialData);
    bool CreateIndexBuffer(
        FRenderDevice& Device,
        const FRenderIndexBufferDesc& Desc,
        const void* InitialData);

    void SetVertexBuffer(const TSharedPtr<FVertexBuffer>& Buffer);
    void SetIndexBuffer(const TSharedPtr<FIndexBuffer>& Buffer);
    void SetProgram(const TSharedPtr<FShaderProgram>& Program);
    void SetShaderSource(const FShaderProgramSourceDesc& Source);
    // Explicit override for custom shaders that do not use u_viewProjection.
    void SetViewProjectionUniform(const FShaderUniform& Uniform);
    bool SetViewProjectionUniformName(const char* UniformName);
    void SetWorldTransformUniform(const FShaderUniform& Uniform);
    void SetBaseColor(const FShaderUniform& Sampler, const TSharedPtr<FTexture>& Texture);
    void SetPipelineState(const FRenderPipelineState& State);
    void SetGeometryRange(uint32_t InVertexCount, uint32_t InFirstVertex = 0);
    void SetIndexedGeometryRange(
        uint32_t InIndexCount,
        uint32_t InFirstIndex = 0,
        int32_t InVertexOffset = 0);
    // Bounds are expressed in mesh-local space and transformed for scene culling.
    void SetBounds(const FVector3f& Center, float Radius);
    void SetVisibilityMask(uint32_t Mask);
    void SetVisible(bool bInVisible);

    const FPrimitiveComponentRenderData& GetRenderData() const { return RenderData; }

protected:
    void SerializePrimitiveState(FArchive& Ar);

    // Override only when the derived component serializes enough source data to
    // rebuild every active geometry resource after loading.
    virtual bool HasAssetBackedGeometrySource() const { return false; }

    void OnRegister() override;
    void OnUnregister() override;
    void OnTransformUpdated() override;

    // Replaces the component's geometry with buffers owned by a shared mesh
    // asset. The component keeps the shared owners alive for the render scene.
    void SetMeshGeometry(
        const TSharedPtr<FVertexBuffer>& InVertexBuffer,
        const TSharedPtr<FIndexBuffer>& InIndexBuffer,
        uint32_t InVertexCount,
        uint32_t InIndexCount);
    void SetMeshGeometryAndBounds(
        const TSharedPtr<FVertexBuffer>& InVertexBuffer,
        const TSharedPtr<FIndexBuffer>& InIndexBuffer,
        uint32_t InVertexCount,
        uint32_t InIndexCount,
        const FVector3f& BoundsCenter,
        float BoundsRadius,
        const TSharedPtr<FStorageBuffer>& InIndirectArguments = TSharedPtr<FStorageBuffer>(),
        uint32_t InIndirectDrawCount = 0,
        const TSharedPtr<FStorageBuffer>& InTileBounds = TSharedPtr<FStorageBuffer>(),
        const TSharedPtr<FStorageBuffer>& InTileCommandSource = TSharedPtr<FStorageBuffer>(),
        const TSharedPtr<FShaderProgram>& InTileVisibilityProgram = TSharedPtr<FShaderProgram>());

    void SetResolvedMaterial(TSharedPtr<const FMaterial>&& Material);
    void SetResolvedMaterial(FMaterial&& Material);
    void MarkRenderStateDirty();
    void MarkRenderTransformDirty();

private:
    void ApplyGeometryRangeOverride(uint32_t MeshVertexCount, uint32_t MeshIndexCount);

    FPrimitiveComponentRenderData RenderData;

    // Geometry ranges authored on the component override the complete range
    // supplied by a mesh asset. Keep the request independently of the currently
    // assigned GPU resources so replacing/reinitializing a mesh cannot erase it.
    bool bHasGeometryRangeOverride = false;
    bool bGeometryRangeOverrideIsIndexed = false;
    uint32_t GeometryRangeOverrideCount = 0;
    uint32_t GeometryRangeOverrideFirst = 0;
    int32_t GeometryRangeOverrideVertexOffset = 0;
};
