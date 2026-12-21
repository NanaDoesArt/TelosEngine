#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/Texture.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

// A texture/sampler binding carried by a draw packet.
struct FDrawTextureBinding
{
    uint8_t Stage = 0;
    FShaderUniform SamplerUniform;
    TSharedPtr<FTexture> Texture;
};

// A resolved shader uniform value carried by a draw packet. The packet owns
// the value bytes so the same contract works for scene, UI and material draws.
struct FDrawUniformBinding
{
    FShaderUniform Uniform;
    TArray<uint8_t> Data;
    uint16_t Count = 1;
};

// Renderer-agnostic draw packet: the resolved rendering inputs for one draw.
// Packets are populated by any drawing layer (scene renderer, UI renderer or
// material instances) and consumed by FDrawList.
struct RenderCore_API FDrawPacket
{
    TSharedPtr<FShaderProgram> Program;
    FRenderPipelineState PipelineState;

    TSharedPtr<FVertexBuffer> VertexBuffer;
    TSharedPtr<FIndexBuffer> IndexBuffer;
    bool bIndexed = false;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
    uint32_t VertexCount = 0;
    uint32_t FirstVertex = 0;

    TArray<FDrawTextureBinding> TextureBindings;
    TArray<FDrawUniformBinding> UniformBindings;

    // Opaque draws (no blending) can be reordered by pipeline, shader and
    // resource state; blended draws preserve their required ordering.
    bool IsOpaque() const
    {
        return !PipelineState.bBlendEnabled && PipelineState.ColorBlendStates.Num() == 0;
    }

    void SetUniformData(
        const FShaderUniform& Uniform,
        const void* Data,
        uint32_t Size,
        uint16_t Count = 1);

    template <typename T>
    void SetUniform(const FShaderUniform& Uniform, const T& Value, uint16_t Count = 1)
    {
        SetUniformData(Uniform, &Value, static_cast<uint32_t>(sizeof(T)), Count);
    }

    void AddTextureBinding(
        uint8_t Stage,
        const FShaderUniform& Sampler,
        const TSharedPtr<FTexture>& Texture);
};
