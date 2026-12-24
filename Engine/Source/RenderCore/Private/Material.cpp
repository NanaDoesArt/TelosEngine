#include "RenderCore/Material.h"

#include "RenderCore/RenderTargetResource.h"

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
            Value.Data.Empty();
            const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
            for (uint32_t Index = 0; Index < Size; ++Index)
                Value.Data.Add(Bytes[Index]);
            Value.Uniform = Uniform;
            Value.Count = Count;
            return;
        }
    }

    FMaterialUniformValue& Value = UniformValues.Emplace();
    Value.Uniform = Uniform;
    Value.Data.Empty();
    const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
    for (uint32_t Index = 0; Index < Size; ++Index)
        Value.Data.Add(Bytes[Index]);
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

bool FMaterial::HasSameParameters(const FMaterial& Other) const
{
    if (!(PipelineState == Other.PipelineState)
        || UniformValues.Num() != Other.UniformValues.Num()
        || TextureBindings.Num() != Other.TextureBindings.Num())
        return false;

    for (int32_t Index = 0; Index < UniformValues.Num(); ++Index)
    {
        const FMaterialUniformValue& A = UniformValues[Index];
        const FMaterialUniformValue& B = Other.UniformValues[Index];
        if (A.Uniform.GetDesc().Name != B.Uniform.GetDesc().Name
            || A.Count != B.Count || A.Data.Num() != B.Data.Num())
            return false;
        for (int32_t ByteIndex = 0; ByteIndex < A.Data.Num(); ++ByteIndex)
            if (A.Data[ByteIndex] != B.Data[ByteIndex])
                return false;
    }

    for (int32_t Index = 0; Index < TextureBindings.Num(); ++Index)
    {
        const FDrawTextureBinding& A = TextureBindings[Index];
        const FDrawTextureBinding& B = Other.TextureBindings[Index];
        if (A.Stage != B.Stage
            || A.SamplerUniform.GetDesc().Name != B.SamplerUniform.GetDesc().Name
            || A.Texture.Get() != B.Texture.Get())
            return false;
        if (A.Texture.IsValid() && A.Texture->GetGeneration() != B.Texture->GetGeneration())
            return false;
    }
    return true;
}

bool FMaterial::Apply(FDrawPacket& Packet) const
{
    return Apply(Packet, Program);
}

bool FMaterial::Apply(
    FDrawPacket& Packet,
    const TSharedPtr<FShaderProgram>& ResolvedProgram) const
{
    if (!ResolvedProgram.IsValid() || !ResolvedProgram->IsValid()
        || ResolvedProgram->IsCompute())
    {
        return false;
    }

    Packet.Program = ResolvedProgram;
    Packet.PipelineState = PipelineState;

    for (const FMaterialUniformValue& Value : UniformValues)
        Packet.SetUniformData(Value.Uniform, Value.Data.GetData(),
            static_cast<uint32_t>(Value.Data.Num()), Value.Count);

    // A scene primitive may already provide borrowed per-object textures. Once
    // the material adds its own bindings the packet must own the combined list;
    // AddTextureBinding clears the borrowed view, so preserve it first.
    if (Packet.BorrowedTextureBindings)
    {
        const TArray<FDrawTextureBinding>& Borrowed = *Packet.BorrowedTextureBindings;
        for (const FDrawTextureBinding& Binding : Borrowed)
            Packet.TextureBindings.Add(Binding);
        Packet.BorrowedTextureBindings = nullptr;
    }

    for (const FDrawTextureBinding& Binding : TextureBindings)
        Packet.AddTextureBinding(Binding.Stage, Binding.SamplerUniform, Binding.Texture);

    return true;
}

bool FMaterial::Apply(FDrawPacket& Packet, FShaderProgram& ResolvedProgram) const
{
    if (!ResolvedProgram.IsValid() || ResolvedProgram.IsCompute())
        return false;

    Packet.BorrowProgram(ResolvedProgram);
    Packet.PipelineState = PipelineState;

    for (const FMaterialUniformValue& Value : UniformValues)
        Packet.SetUniformData(Value.Uniform, Value.Data.GetData(),
            static_cast<uint32_t>(Value.Data.Num()), Value.Count);

    if (Packet.BorrowedTextureBindings)
    {
        const TArray<FDrawTextureBinding>& Borrowed = *Packet.BorrowedTextureBindings;
        for (const FDrawTextureBinding& Binding : Borrowed)
            Packet.TextureBindings.Add(Binding);
        Packet.BorrowedTextureBindings = nullptr;
    }

    for (const FDrawTextureBinding& Binding : TextureBindings)
        Packet.AddTextureBinding(Binding.Stage, Binding.SamplerUniform, Binding.Texture);

    return true;
}

bool FMaterial::Apply(FRenderPass& Pass, FShaderProgram& ResolvedProgram) const
{
    if (!ResolvedProgram.IsValid() || ResolvedProgram.IsCompute())
        return false;

    Pass.SetPipelineState(PipelineState);
    if (!Pass.BindProgram(ResolvedProgram))
        return false;

    for (const FMaterialUniformValue& Value : UniformValues)
    {
        if (!Pass.SetUniform(Value.Uniform, Value.Data.GetData(), Value.Count))
            return false;
    }

    for (const FDrawTextureBinding& Binding : TextureBindings)
    {
        if (!Binding.Texture.IsValid() || !Binding.Texture->IsValid()
            || !Pass.BindTexture(Binding.Stage, Binding.SamplerUniform, Binding.Texture))
        {
            return false;
        }
    }

    return true;
}
