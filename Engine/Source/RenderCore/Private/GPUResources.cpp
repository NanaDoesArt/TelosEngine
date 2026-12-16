#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderTargetResource.h"

bool FVertexBuffer::Create(IRHIDevice& Device, const FRHIVertexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDesc.Layout.IsValid() || InDesc.Size == 0 || !InitialData)
        return false;
    Resource = Device.CreateVertexBuffer(InDesc, InitialData);
    if (!Resource.IsValid())
        return false;
    Desc = InDesc;
    return true;
}

void FVertexBuffer::Destroy()
{
    Resource.Reset();
    Desc = FRHIVertexBufferDesc();
}

bool FVertexBuffer::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

bool FIndexBuffer::Create(IRHIDevice& Device, const FRHIIndexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (InDesc.Size == 0 || !InitialData)
        return false;
    Resource = Device.CreateIndexBuffer(InDesc, InitialData);
    if (!Resource.IsValid())
        return false;
    Desc = InDesc;
    return true;
}

void FIndexBuffer::Destroy()
{
    Resource.Reset();
    Desc = FRHIIndexBufferDesc();
}

bool FIndexBuffer::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

bool FShaderProgram::Create(
    IRHIDevice& Device,
    const FRHIShaderProgramDesc& Desc,
    const TArray<FRHIShaderParameter>& InParameters)
{
    Destroy();
    if (!Desc.IsValid())
        return false;

    Resource = Device.CreateShaderProgram(Desc);
    if (!Resource.IsValid() || !Resource->IsValid())
        return false;

    Parameters = InParameters;
    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (Parameter.Name.IsEmpty() || !Parameter.bUsed)
            continue;

        FRHIUniformDesc UniformDesc;
        UniformDesc.Name = Parameter.Name.CStr();
        UniformDesc.Count = Parameter.ArrayCount == 0 ? 1 : Parameter.ArrayCount;

        if (Parameter.Kind == ERHIShaderParameterKind::Uniform)
        {
            if (Parameter.ValueType == ERHIShaderParameterValueType::Matrix)
            {
                if (Parameter.RowCount == 3 && Parameter.ColumnCount == 3)
                    UniformDesc.Type = ERHIUniformType::Mat3;
                else if (Parameter.RowCount == 4 && Parameter.ColumnCount == 4)
                    UniformDesc.Type = ERHIUniformType::Mat4;
                else
                {
                    Destroy();
                    return false;
                }
            }
            else if (Parameter.ValueType == ERHIShaderParameterValueType::Scalar
                || Parameter.ValueType == ERHIShaderParameterValueType::Vector)
            {
                // BGFX represents scalar/vector values in a vec4 uniform slot.
                // Upload packing is handled by the renderer-facing uniform API.
                UniformDesc.Type = ERHIUniformType::Vec4;
            }
            else
            {
                Destroy();
                return false;
            }
        }
        else if (Parameter.Kind == ERHIShaderParameterKind::Texture)
        {
            UniformDesc.Type = ERHIUniformType::Sampler;
        }
        else
        {
            // Buffer and storage resources need dedicated RHI binding objects;
            // do not pretend that a uniform handle represents those resources.
            continue;
        }

        FBinding& Binding = Bindings.Emplace();
        Binding.Name = Parameter.Name;
        if (!Binding.Uniform.Create(Device, UniformDesc))
        {
            Destroy();
            return false;
        }
    }

    return true;
}

void FShaderProgram::Destroy()
{
    Bindings.Empty();
    Parameters.Empty();
    Resource.Reset();
}

bool FShaderProgram::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

const FShaderProgramParameter* FShaderProgram::FindParameter(const char* Name) const
{
    if (!Name || !Name[0])
        return nullptr;
    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (Parameter.Name == Name)
            return &Parameter;
    }
    return nullptr;
}

const FShaderProgramParameter* FShaderProgram::FindParameter(ERHIShaderStage Stage, const char* Name) const
{
    if (!Name || !Name[0])
        return nullptr;

    const uint8_t StageMask = RHIShaderStageBit(Stage);
    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (Parameter.Name == Name
            && (Parameter.StageMask == 0 || (Parameter.StageMask & StageMask) != 0))
        {
            return &Parameter;
        }
    }
    return nullptr;
}

FShaderUniform* FShaderProgram::FindUniformBinding(const char* Name)
{
    if (!Name || !Name[0])
        return nullptr;
    for (FBinding& Binding : Bindings)
    {
        if (Binding.Name == Name)
            return &Binding.Uniform;
    }
    return nullptr;
}

FShaderUniform* FShaderProgram::FindTextureBinding(const char* Name)
{
    if (!Name || !Name[0])
        return nullptr;
    // Texture parameters own the backend sampler binding under the texture's
    // canonical name. Also accept the reflected sampler name and resolve it to
    // the paired texture sharing the same register slot.
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (Parameter && Parameter->Kind == ERHIShaderParameterKind::Texture)
        return FindUniformBinding(Parameter->Name.CStr());

    if (Parameter && Parameter->Kind == ERHIShaderParameterKind::Sampler)
    {
        for (const FShaderProgramParameter& Candidate : Parameters)
        {
            if (Candidate.Kind == ERHIShaderParameterKind::Texture
                && Candidate.BindingSlot == Parameter->BindingSlot)
            {
                return FindUniformBinding(Candidate.Name.CStr());
            }
        }
    }
    return nullptr;
}

bool FShaderProgram::SetUniform(
    FRenderPass& Pass,
    const char* Name,
    const void* Data,
    uint16_t Count)
{
    if (!Data || Count == 0)
        return false;

    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || Parameter->Kind != ERHIShaderParameterKind::Uniform
        || Count > (Parameter->ArrayCount == 0 ? 1 : Parameter->ArrayCount))
    {
        return false;
    }

    FShaderUniform* Binding = FindUniformBinding(Name);
    if (!Binding || !Binding->IsValid())
        return false;

    if (Parameter->ValueType == ERHIShaderParameterValueType::Scalar
        || Parameter->ValueType == ERHIShaderParameterValueType::Vector)
    {
        // BGFX exposes scalar and vector uniforms through vec4 slots. Reflected
        // shader values are tightly packed, so expand each element to four floats
        // before submitting it (otherwise scalar/vec2/vec3 uploads can read past
        // the caller's data).
        if (Parameter->ScalarType != ERHIShaderScalarType::Float
            || Parameter->ComponentCount == 0
            || Parameter->ComponentCount > 4)
        {
            return false;
        }

        const uint32_t Components = Parameter->ComponentCount;
        const float* Source = static_cast<const float*>(Data);
        TArray<float> PackedData;
        PackedData.Reserve(static_cast<int32_t>(Count) * 4);
        for (uint16_t Element = 0; Element < Count; ++Element)
        {
            const float* Value = Source + static_cast<uint32_t>(Element) * Components;
            for (uint32_t Component = 0; Component < 4; ++Component)
                PackedData.Add(Component < Components ? Value[Component] : 0.0f);
        }
        Pass.SetUniform(*Binding, PackedData.GetData(), Count);
        return true;
    }

    if (Parameter->ValueType == ERHIShaderParameterValueType::Matrix
        && Parameter->ScalarType != ERHIShaderScalarType::Float)
    {
        return false;
    }

    Pass.SetUniform(*Binding, Data, Count);
    return true;
}

bool FShaderProgram::BindTexture(
    FRenderPass& Pass,
    const char* Name,
    FTexture& Texture)
{
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || (Parameter->Kind != ERHIShaderParameterKind::Texture
            && Parameter->Kind != ERHIShaderParameterKind::Sampler)
        || Parameter->BindingSlot > 0xFFu)
    {
        return false;
    }

    FShaderUniform* Binding = FindTextureBinding(Name);
    if (!Binding || !Binding->IsValid())
        return false;

    Pass.BindTexture(static_cast<uint8_t>(Parameter->BindingSlot), *Binding, Texture);
    return true;
}

bool FShaderUniform::Create(IRHIDevice& Device, const FRHIUniformDesc& InDesc)
{
    Destroy();
    if (!InDesc.IsValid())
        return false;
    Resource = Device.CreateUniform(InDesc);
    if (!Resource.IsValid() || !Resource->IsValid())
        return false;
    Desc = InDesc;
    return true;
}

void FShaderUniform::Destroy()
{
    Resource.Reset();
    Desc = FRHIUniformDesc();
}

bool FShaderUniform::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}
