#pragma once

#include "RendererAPI.h"
#include "Containers/Array.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/Texture.h"
#include "RenderCore/ShaderProgramFactory.h"

#include <cstdint>

// A renderer-facing primitive. Resources are non-owning and must outlive the
// primitive registration. Gameplay objects never enter the Scene module.
struct FScenePrimitive
{
    uint64_t Id = 0;
    TSharedPtr<FVertexBuffer> VertexBufferOwner;
    TSharedPtr<FIndexBuffer> IndexBufferOwner;
    FVertexBuffer* VertexBuffer = nullptr;
    FIndexBuffer* IndexBuffer = nullptr;
    FShaderProgram* Program = nullptr;

    // When Program is null, the scene renderer can build and cache a program
    // from this source description through the RenderCore shader service.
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

    bool IsRenderable() const
    {
        const bool bHasProgram = Program && Program->IsValid();
        const bool bHasShaderSource =
            (!ShaderSource.VertexSourcePath.IsEmpty() || !ShaderSource.VertexSource.IsEmpty())
            && (!ShaderSource.FragmentSourcePath.IsEmpty() || !ShaderSource.FragmentSource.IsEmpty())
            && !ShaderSource.VertexEntryPoint.IsEmpty()
            && !ShaderSource.FragmentEntryPoint.IsEmpty();

        if (!bVisible || (!bHasProgram && !bHasShaderSource)
            || !VertexBuffer || !VertexBuffer->IsValid())
        {
            return false;
        }

        const FRenderVertexBufferDesc& VertexDesc = VertexBuffer->GetDesc();
        if (!VertexDesc.Layout.IsValid() || VertexDesc.Layout.Stride == 0)
            return false;

        const uint64_t AvailableVertices = VertexDesc.Size / VertexDesc.Layout.Stride;
        if (IndexCount > 0)
        {
            if (!IndexBuffer || !IndexBuffer->IsValid())
                return false;
            const uint64_t IndexStride = IndexBuffer->GetDesc().b32BitIndices
                ? sizeof(uint32_t) : sizeof(uint16_t);
            const uint64_t AvailableIndices = IndexBuffer->GetDesc().Size / IndexStride;
            return static_cast<uint64_t>(FirstIndex) + IndexCount <= AvailableIndices;
        }

        return VertexCount > 0
            && static_cast<uint64_t>(FirstVertex) + VertexCount <= AvailableVertices;
    }
};

// Renderer-facing representation of a world's renderable state. It is owned by
// Renderer scene storage and deliberately has no RObject/gameplay dependencies.
class Renderer_API FScene
{
public:
    FScene() = default;
    ~FScene() = default;

    FScene(const FScene&) = delete;
    FScene& operator=(const FScene&) = delete;

    uint64_t AddPrimitive(const FScenePrimitive& Primitive);
    bool UpdatePrimitive(uint64_t PrimitiveId, const FScenePrimitive& Primitive);
    bool RemovePrimitive(uint64_t PrimitiveId);
    FScenePrimitive* FindPrimitive(uint64_t PrimitiveId);
    const FScenePrimitive* FindPrimitive(uint64_t PrimitiveId) const;
    void GatherVisiblePrimitives(uint32_t ViewMask, TArray<const FScenePrimitive*>& OutPrimitives) const;
    const FScenePrimitive* GetPrimitiveAt(uint32_t Index) const;
    uint32_t GetPrimitiveCount() const { return static_cast<uint32_t>(Primitives.Num()); }

private:
    TArray<FScenePrimitive> Primitives;
    uint64_t NextPrimitiveId = 1;
};
