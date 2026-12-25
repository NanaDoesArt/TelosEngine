#include "RenderCore/DrawPacket.h"

#include <cstring>
#include <limits>

void FDrawPacket::ResetForReuse()
{
    Program.Reset();
    BorrowedProgram = nullptr;
    PipelineState.Reset();
    VertexBuffer.Reset();
    BorrowedVertexBuffer = nullptr;
    BorrowedVertexBufferOwner = nullptr;
    IndexBuffer.Reset();
    BorrowedIndexBuffer = nullptr;
    BorrowedIndexBufferOwner = nullptr;
    IndirectArguments.Reset();
    TileBounds.Reset();
    TileCommandSource.Reset();
    TileVisibilityProgram.Reset();
    TileCullViewProjection = FMatrix4x4f::Identity();
    TileCullWorld = FMatrix4x4f::Identity();
    BorrowedIndirectArguments = nullptr;
    BorrowedIndirectArgumentsOwner = nullptr;
    IndirectDrawCount = 0;
    IndirectDrawStride = 20;
    bIndexed = false;
    IndexCount = 0;
    FirstIndex = 0;
    VertexOffset = 0;
    VertexCount = 0;
    FirstVertex = 0;
    InstanceCount = 1;
    BorrowedTextureBindings = nullptr;
    TextureBindings.Empty();
    UniformBindings.Empty();
    UniformData.Empty();
}

void FDrawPacket::SetUniformData(
    const FShaderUniform& Uniform,
    const void* Data,
    uint32_t Size,
    uint16_t Count,
    bool bUseUploadSizeForBufferRange)
{
    if (!Uniform.IsValid() || !Data || Size == 0 || Count == 0)
        return;

    const int32_t CurrentSize = UniformData.Num();
    if (Size > static_cast<uint32_t>(std::numeric_limits<int32_t>::max() - CurrentSize))
        return;

    const uint32_t Offset = static_cast<uint32_t>(CurrentSize);
    UniformData.Append(static_cast<const uint8_t*>(Data), static_cast<int32_t>(Size));

    FDrawUniformBinding& Binding = UniformBindings.Emplace();
    Binding.Uniform = &Uniform;
    Binding.Offset = Offset;
    Binding.Size = Size;
    Binding.Count = Count;
    Binding.bUseUploadSizeForBufferRange = bUseUploadSizeForBufferRange;
}

void FDrawPacket::MaterializeBorrowedTextureBindings()
{
    if (!BorrowedTextureBindings)
        return;

    const TArray<FDrawTextureBinding>* Source = BorrowedTextureBindings;
    BorrowedTextureBindings = nullptr;
    if (Source == &TextureBindings)
        return;

    TextureBindings.Reserve(TextureBindings.Num() + Source->Num());
    for (const FDrawTextureBinding& Existing : *Source)
        TextureBindings.Add(Existing);
}

void FDrawPacket::AddTextureBinding(
    uint8_t Stage,
    const FShaderUniform& Sampler,
    const TSharedPtr<FTexture>& Texture)
{
    if (!Sampler.IsValid() || !Texture.IsValid())
        return;

    BorrowedTextureBindings = nullptr;
    FDrawTextureBinding& Binding = TextureBindings.Emplace();
    Binding.Stage = Stage;
    Binding.SamplerUniform = Sampler;
    Binding.Texture = Texture;
    Binding.BorrowedTexture = nullptr;
}

void FDrawPacket::AddBorrowedTextureBinding(
    uint8_t Stage,
    const FShaderUniform& Sampler,
    FTexture& Texture)
{
    if (!Sampler.IsValid() || !Texture.IsValid())
        return;

    BorrowedTextureBindings = nullptr;
    FDrawTextureBinding& Binding = TextureBindings.Emplace();
    Binding.Stage = Stage;
    Binding.SamplerUniform = Sampler;
    Binding.BorrowedTexture = &Texture;
}
