#include "RenderCore/DrawPacket.h"

#include <cstring>

void FDrawPacket::SetUniformData(
    const FShaderUniform& Uniform,
    const void* Data,
    uint32_t Size,
    uint16_t Count)
{
    if (!Uniform.IsValid() || !Data || Size == 0 || Count == 0)
        return;

    FDrawUniformBinding& Binding = UniformBindings.Emplace();
    Binding.Uniform = Uniform;
    Binding.Data.SetNum(static_cast<int32_t>(Size));
    std::memcpy(Binding.Data.GetData(), Data, Size);
    Binding.Count = Count;
}

void FDrawPacket::AddTextureBinding(
    uint8_t Stage,
    const FShaderUniform& Sampler,
    const TSharedPtr<FTexture>& Texture)
{
    if (!Sampler.IsValid() || !Texture.IsValid())
        return;

    FDrawTextureBinding& Binding = TextureBindings.Emplace();
    Binding.Stage = Stage;
    Binding.SamplerUniform = Sampler;
    Binding.Texture = Texture;
}
