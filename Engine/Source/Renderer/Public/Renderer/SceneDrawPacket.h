#pragma once

#include "Renderer/Scene.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/RenderTargetResource.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"

// A texture/sampler binding carried by a draw packet.
struct FSceneDrawTextureBinding
{
    uint8_t Stage = 0;
    const FShaderUniform* SamplerUniform = nullptr;
    TSharedPtr<FTexture> Texture;
};

// Renderer-owned draw packet: the resolved rendering inputs for one primitive.
// The packet borrows the source primitive (uniform values, world transform and
// shader-source fallback data) and carries the resolved program, pipeline state,
// vertex/index buffer bindings, geometry range and texture bindings.
struct FSceneDrawPacket
{
    const FScenePrimitive* Primitive = nullptr;
    TSharedPtr<FShaderProgram> Program;
    FRenderPipelineState PipelineState;

    TSharedPtr<FVertexBuffer> VertexBuffer;
    TSharedPtr<FIndexBuffer> IndexBuffer;
    bool bIndexed = false;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
    uint32_t VertexCount = 0;
    uint32_t FirstVertex = 0;

    TArray<FSceneDrawTextureBinding> TextureBindings;

    // Opaque draws (no blending) can be sorted by pipeline, shader and
    // resource state; blended draws preserve their required ordering.
    bool IsOpaque() const
    {
        return !PipelineState.bBlendEnabled && PipelineState.ColorBlendStates.Num() == 0;
    }
};
