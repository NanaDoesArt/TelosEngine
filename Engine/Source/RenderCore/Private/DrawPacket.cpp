#include "RenderCore/DrawPacket.h"

#include <cstring>
#include <limits>

void FDrawPacket::ResetForReuse()
{
    Program.Reset();
    PipelineState.Reset();
    VertexBuffer.Reset();
    IndexBuffer.Reset();
    bIndexed = false;
    IndexCount = 0;
    FirstIndex = 0;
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
    uint16_t Count)
{
    if (!Uniform.IsValid() || !Data || Size == 0 || Count == 0)
        return;

    const int32_t CurrentSize = UniformData.Num();
    if (Size > static_cast<uint32_t>(std::numeric_limits<int32_t>::max() - CurrentSize))
        return;

    const uint32_t Offset = static_cast<uint32_t>(CurrentSize);
    UniformData.SetNum(CurrentSize + static_cast<int32_t>(Size));
    std::memcpy(UniformData.GetData() + Offset, Data, Size);

    FDrawUniformBinding& Binding = UniformBindings.Emplace();
    Binding.Uniform = Uniform;
    Binding.Offset = Offset;
    Binding.Size = Size;
    Binding.Count = Count;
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
}
