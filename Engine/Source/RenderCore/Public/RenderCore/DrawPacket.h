#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/Texture.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"
#include "Math/Math.h"

#include <cstdint>

// A texture/sampler binding carried by a draw packet.
struct FDrawTextureBinding
{
    uint8_t Stage = 0;
    FShaderUniform SamplerUniform;
    TSharedPtr<FTexture> Texture;
    FTexture* BorrowedTexture = nullptr;

    FTexture* GetTexture() const { return Texture.IsValid() ? Texture.Get() : BorrowedTexture; }
};

// A resolved shader uniform value carried by a draw packet. The payload bytes
// live in FDrawPacket::UniformData so a packet can be reused without allocating
// separate storage for every uniform. The reflected uniform handle is borrowed;
// callers must keep it alive while the packet is emitted (scene primitives and
// shader programs both outlive their packets). Packets are renderer-agnostic:
// the same contract works for scene, UI and material draws.
struct FDrawUniformBinding
{
    const FShaderUniform* Uniform = nullptr;
    uint32_t Offset = 0;
    uint32_t Size = 0;
    uint16_t Count = 1;
    // Only true when the shader is guaranteed to access this uploaded prefix only.
    bool bUseUploadSizeForBufferRange = false;
};

// Renderer-agnostic draw packet: the resolved rendering inputs for one draw.
// Packets are populated by any drawing layer (scene renderer, UI renderer or
// material instances) and consumed by FDrawList. Sorting policy is not implied
// by the packet; FDrawList callers supply an explicit FDrawSortPolicy.
struct RenderCore_API FDrawPacket
{
    TSharedPtr<FShaderProgram> Program;
    FShaderProgram* BorrowedProgram = nullptr;
    FRenderPipelineState PipelineState;

    TSharedPtr<FVertexBuffer> VertexBuffer;
    FVertexBuffer* BorrowedVertexBuffer = nullptr;
    // Optional pointer to the scene-owned shared handle. The pass copies it once
    // into its frame-fence retention list when this buffer is first bound.
    const TSharedPtr<FVertexBuffer>* BorrowedVertexBufferOwner = nullptr;
    TSharedPtr<FIndexBuffer> IndexBuffer;
    FIndexBuffer* BorrowedIndexBuffer = nullptr;
    const TSharedPtr<FIndexBuffer>* BorrowedIndexBufferOwner = nullptr;
    TSharedPtr<FStorageBuffer> IndirectArguments;
    TSharedPtr<FStorageBuffer> TileBounds;
    TSharedPtr<FStorageBuffer> TileCommandSource;
    TSharedPtr<FShaderProgram> TileVisibilityProgram;
    FMatrix4x4f TileCullViewProjection = FMatrix4x4f::Identity();
    FMatrix4x4f TileCullWorld = FMatrix4x4f::Identity();
    FStorageBuffer* BorrowedIndirectArguments = nullptr;
    const TSharedPtr<FStorageBuffer>* BorrowedIndirectArgumentsOwner = nullptr;
    uint32_t IndirectDrawCount = 0;
    uint32_t IndirectDrawStride = 20;
    bool bIndexed = false;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
    // Signed base-vertex adjustment, matching the underlying RHI indexed draw.
    int32_t VertexOffset = 0;
    uint32_t VertexCount = 0;
    uint32_t FirstVertex = 0;
    // Number of instances in this draw; defaults to the existing single-object path.
    uint32_t InstanceCount = 1;

    TArray<FDrawTextureBinding> TextureBindings;
    const TArray<FDrawTextureBinding>* BorrowedTextureBindings = nullptr;
    TArray<FDrawUniformBinding> UniformBindings;
    TArray<uint8_t> UniformData;

    // Resets the packet while preserving array capacities for reuse by FDrawList.
    void ResetForReuse();

    const uint8_t* GetUniformData(const FDrawUniformBinding& Binding) const
    {
        if (Binding.Size == 0
            || static_cast<uint32_t>(UniformData.Num()) < Binding.Offset
            || Binding.Size > static_cast<uint32_t>(UniformData.Num()) - Binding.Offset)
        {
            return nullptr;
        }
        return UniformData.GetData() + Binding.Offset;
    }

    void SetUniformData(
        const FShaderUniform& Uniform,
        const void* Data,
        uint32_t Size,
        uint16_t Count = 1,
        bool bUseUploadSizeForBufferRange = false);

    template <typename T>
    void SetUniform(const FShaderUniform& Uniform, const T& Value, uint16_t Count = 1)
    {
        SetUniformData(Uniform, &Value, static_cast<uint32_t>(sizeof(T)), Count);
    }

    void AddTextureBinding(
        uint8_t Stage,
        const FShaderUniform& Sampler,
        const TSharedPtr<FTexture>& Texture);

    const TArray<FDrawTextureBinding>& GetTextureBindings() const
    {
        return BorrowedTextureBindings ? *BorrowedTextureBindings : TextureBindings;
    }

    FShaderProgram* GetProgram() const { return Program.IsValid() ? Program.Get() : BorrowedProgram; }
    FVertexBuffer* GetVertexBuffer() const { return VertexBuffer.IsValid() ? VertexBuffer.Get() : BorrowedVertexBuffer; }
    FIndexBuffer* GetIndexBuffer() const { return IndexBuffer.IsValid() ? IndexBuffer.Get() : BorrowedIndexBuffer; }
    FStorageBuffer* GetIndirectArguments() const
    {
        return IndirectArguments.IsValid() ? IndirectArguments.Get() : BorrowedIndirectArguments;
    }
    const TSharedPtr<FStorageBuffer>* GetIndirectArgumentsOwner() const
    {
        return IndirectArguments.IsValid() ? &IndirectArguments : BorrowedIndirectArgumentsOwner;
    }
    const TSharedPtr<FVertexBuffer>* GetVertexBufferOwner() const
    {
        return VertexBuffer.IsValid() ? &VertexBuffer : BorrowedVertexBufferOwner;
    }
    const TSharedPtr<FIndexBuffer>* GetIndexBufferOwner() const
    {
        return IndexBuffer.IsValid() ? &IndexBuffer : BorrowedIndexBufferOwner;
    }

    void BorrowProgram(FShaderProgram& InProgram) { Program.Reset(); BorrowedProgram = &InProgram; }
    void BorrowVertexBuffer(FVertexBuffer& InBuffer)
    {
        VertexBuffer.Reset();
        BorrowedVertexBuffer = &InBuffer;
        BorrowedVertexBufferOwner = nullptr;
    }
    void BorrowVertexBuffer(const TSharedPtr<FVertexBuffer>& InBuffer)
    {
        VertexBuffer.Reset();
        BorrowedVertexBuffer = InBuffer.Get();
        BorrowedVertexBufferOwner = &InBuffer;
    }
    void BorrowIndexBuffer(FIndexBuffer& InBuffer)
    {
        IndexBuffer.Reset();
        BorrowedIndexBuffer = &InBuffer;
        BorrowedIndexBufferOwner = nullptr;
    }
    void BorrowIndexBuffer(const TSharedPtr<FIndexBuffer>& InBuffer)
    {
        IndexBuffer.Reset();
        BorrowedIndexBuffer = InBuffer.Get();
        BorrowedIndexBufferOwner = &InBuffer;
    }
    void BorrowIndirectArguments(const TSharedPtr<FStorageBuffer>& InArguments)
    {
        IndirectArguments.Reset();
        BorrowedIndirectArguments = InArguments.Get();
        BorrowedIndirectArgumentsOwner = &InArguments;
    }
    void BorrowIndirectArguments(FStorageBuffer& InArguments)
    {
        IndirectArguments.Reset();
        BorrowedIndirectArguments = &InArguments;
        BorrowedIndirectArgumentsOwner = nullptr;
    }
    void AddBorrowedTextureBinding(uint8_t Stage, const FShaderUniform& Sampler, FTexture& Texture);
    // Converts the currently borrowed texture array into packet-owned entries
    // without discarding them. Call before appending resources that must coexist.
    void MaterializeBorrowedTextureBindings();

    void BorrowTextureBindings(const TArray<FDrawTextureBinding>& InTextureBindings)
    {
        BorrowedTextureBindings = &InTextureBindings;
    }

};
