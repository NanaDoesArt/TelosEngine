#include "RenderCore/Material.h"

#include <cstring>

void FMaterial::SetUniformData(
    const FShaderUniform& Uniform,
    const void* Data,
    uint32_t Size,
    uint16_t Count)
{
    if (!Uniform.IsValid() || !Data || Size == 0 || Count == 0)
        return;

    for (FMaterialUniformValue& Value : UniformValues)
    {
        if (Value.Uniform.GetDesc().Name == Uniform.GetDesc().Name)
        {
            Value.Data.SetNumUninitialized(static_cast<int32_t>(Size));
            std::memcpy(Value.Data.GetData(), Data, Size);
            Value.Uniform = Uniform;
            Value.Count = Count;
            return;
        }
    }

    FMaterialUniformValue& Value = UniformValues.Emplace();
    Value.Uniform = Uniform;
    Value.Data.SetNumUninitialized(static_cast<int32_t>(Size));
    std::memcpy(Value.Data.GetData(), Data, Size);
    Value.Count = Count;
}

void FMaterial::SetTexture(
    uint8_t Stage,
    const FShaderUniform& Sampler,
    const TSharedPtr<FTexture>& Texture)
{
    if (!Sampler.IsValid())
        return;

    for (FDrawTextureBinding& Binding : TextureBindings)
    {
        if (Binding.Stage == Stage
            && Binding.SamplerUniform.GetDesc().Name == Sampler.GetDesc().Name)
        {
            Binding.SamplerUniform = Sampler;
            Binding.Texture = Texture;
            return;
        }
    }

    FDrawTextureBinding& Binding = TextureBindings.Emplace();
    Binding.Stage = Stage;
    Binding.SamplerUniform = Sampler;
    Binding.Texture = Texture;
}

void FMaterial::ClearParameters()
{
    UniformValues.Empty();
    TextureBindings.Empty();
}

bool FMaterial::Apply(FDrawPacket& Packet) const
{
    if (!Program.IsValid() || !Program->IsValid() || Program->IsCompute())
        return false;

    Packet.Program = Program;
    Packet.PipelineState = PipelineState;

    for (const FMaterialUniformValue& Value : UniformValues)
        Packet.SetUniformData(Value.Uniform, Value.Data.GetData(),
            static_cast<uint32_t>(Value.Data.Num()), Value.Count);

    for (const FDrawTextureBinding& Binding : TextureBindings)
        Packet.AddTextureBinding(Binding.Stage, Binding.SamplerUniform, Binding.Texture);

    return true;
}
