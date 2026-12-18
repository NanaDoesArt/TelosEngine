#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/Texture.h"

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

bool FStorageBuffer::Create(
    IRHIDevice& Device,
    const FRHIStorageBufferDesc& InDesc,
    const void* InitialData)
{
    Destroy();
    if (!InDesc.IsValid())
        return false;
    Resource = Device.CreateStorageBuffer(InDesc, InitialData);
    if (!Resource.IsValid() || !Resource->IsValid())
    {
        Resource.Reset();
        return false;
    }
    Desc = InDesc;
    return true;
}

void FStorageBuffer::Destroy()
{
    Resource.Reset();
    Desc = FRHIStorageBufferDesc();
}

bool FStorageBuffer::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

bool FStorageBuffer::Update(uint32_t Offset, const void* Data, uint32_t Size)
{
    return IsValid() && Resource->Update(Offset, Data, Size);
}

bool FStorageBuffer::Readback(uint32_t Offset, void* Data, uint32_t Size)
{
    return IsValid() && Resource->Readback(Offset, Data, Size);
}

bool FShaderProgram::CreateBindings(
    IRHIDevice& Device,
    const TArray<FShaderProgramParameter>& InParameters)
{
    Parameters = InParameters;
    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (Parameter.Name.IsEmpty() || !Parameter.bUsed)
            continue;

        FRHIUniformDesc UniformDesc;
        UniformDesc.Name = Parameter.Name.CStr();
        UniformDesc.Count = Parameter.ArrayCount == 0 ? 1 : Parameter.ArrayCount;

        if (Parameter.Kind == ERenderShaderParameterKind::Uniform)
        {
            if (Parameter.ValueType == ERenderShaderParameterValueType::Matrix)
            {
                if (Parameter.RowCount == 3 && Parameter.ColumnCount == 3)
                    UniformDesc.Type = ERHIUniformType::Mat3;
                else if (Parameter.RowCount == 4 && Parameter.ColumnCount == 4)
                    UniformDesc.Type = ERHIUniformType::Mat4;
                else
                    return false;
            }
            else if (Parameter.ValueType == ERenderShaderParameterValueType::Scalar
                || Parameter.ValueType == ERenderShaderParameterValueType::Vector)
            {
                // The transitional uniform API stores scalar/vector values in a
                // four-float slot. Upload packing is handled by the renderer API.
                UniformDesc.Type = ERHIUniformType::Vec4;
            }
            else
            {
                return false;
            }
        }
        else if (Parameter.Kind == ERenderShaderParameterKind::Texture)
        {
            UniformDesc.Type = ERHIUniformType::Sampler;
        }
        else
        {
            // Buffer and storage resources are bound directly from a caller-owned
            // storage buffer wrapper; sampler states are paired with textures.
            continue;
        }

        FBinding& Binding = Bindings.Emplace();
        Binding.Name = Parameter.Name;
        if (!Binding.Uniform.Create(Device, UniformDesc))
            return false;
    }
    return true;
}

bool FShaderProgram::Create(
    IRHIDevice& Device,
    const FRHIShaderProgramDesc& Desc,
    const TArray<FShaderProgramParameter>& InParameters)
{
    Destroy();
    if (!Desc.IsValid())
        return false;

    Resource = Device.CreateShaderProgram(Desc);
    if (!Resource.IsValid() || !Resource->IsValid())
    {
        Destroy();
        return false;
    }

    bCompute = false;
    if (!CreateBindings(Device, InParameters))
    {
        Destroy();
        return false;
    }
    return true;
}

bool FShaderProgram::Create(
    IRHIDevice& Device,
    const FRHIComputeShaderProgramDesc& Desc,
    const TArray<FShaderProgramParameter>& InParameters)
{
    Destroy();
    if (!Desc.IsValid())
        return false;

    ComputeResource = Device.CreateComputeShaderProgram(Desc);
    if (!ComputeResource.IsValid() || !ComputeResource->IsValid())
    {
        Destroy();
        return false;
    }

    bCompute = true;
    for (uint32_t Index = 0; Index < 3; ++Index)
        ThreadGroupSize[Index] = Desc.ThreadGroupSize[Index] ? Desc.ThreadGroupSize[Index] : 1;

    if (!CreateBindings(Device, InParameters))
    {
        Destroy();
        return false;
    }
    return true;
}

void FShaderProgram::Destroy()
{
    Bindings.Empty();
    Parameters.Empty();
    Resource.Reset();
    ComputeResource.Reset();
    ThreadGroupSize[0] = 1;
    ThreadGroupSize[1] = 1;
    ThreadGroupSize[2] = 1;
    bCompute = false;
}

bool FShaderProgram::IsValid() const
{
    if (bCompute)
        return ComputeResource.IsValid() && ComputeResource->IsValid();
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
    if (Parameter && Parameter->Kind == ERenderShaderParameterKind::Texture)
        return FindUniformBinding(Parameter->Name.CStr());

    if (Parameter && Parameter->Kind == ERenderShaderParameterKind::Sampler)
    {
        for (const FShaderProgramParameter& Candidate : Parameters)
        {
            if (Candidate.Kind == ERenderShaderParameterKind::Texture
                && Candidate.BindingSlot == Parameter->BindingSlot)
            {
                return FindUniformBinding(Candidate.Name.CStr());
            }
        }
    }
    return nullptr;
}

bool FShaderProgram::SetUniformBinding(
    FRenderPass* GraphicsPass,
    FComputePass* ComputePass,
    const char* Name,
    const void* Data,
    uint16_t Count)
{
    if (!Data || Count == 0 || (!GraphicsPass && !ComputePass))
        return false;

    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || Parameter->Kind != ERenderShaderParameterKind::Uniform
        || Count > (Parameter->ArrayCount == 0 ? 1 : Parameter->ArrayCount))
    {
        return false;
    }

    FShaderUniform* Binding = FindUniformBinding(Name);
    if (!Binding || !Binding->IsValid())
        return false;

    const bool bScalarOrVector = Parameter->ValueType == ERenderShaderParameterValueType::Scalar
        || Parameter->ValueType == ERenderShaderParameterValueType::Vector;
    if (bScalarOrVector)
    {
        // The transitional uniform API uses four-float slots for scalar and vector
        // parameters. Reflected values are tightly packed, so expand each element
        // before submission rather than reading past the caller's data.
        if (Parameter->ScalarType != ERenderShaderScalarType::Float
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
        if (GraphicsPass)
            GraphicsPass->SetUniform(*Binding, PackedData.GetData(), Count);
        else
            ComputePass->SetUniform(*Binding, PackedData.GetData(), Count);
        return true;
    }

    if (Parameter->ValueType == ERenderShaderParameterValueType::Matrix
        && Parameter->ScalarType != ERenderShaderScalarType::Float)
    {
        return false;
    }

    if (GraphicsPass)
        GraphicsPass->SetUniform(*Binding, Data, Count);
    else
        ComputePass->SetUniform(*Binding, Data, Count);
    return true;
}

bool FShaderProgram::SetUniform(
    FRenderPass& Pass,
    const char* Name,
    const void* Data,
    uint16_t Count)
{
    if (bCompute)
        return false;
    return SetUniformBinding(&Pass, nullptr, Name, Data, Count);
}

bool FShaderProgram::SetUniform(
    FComputePass& Pass,
    const char* Name,
    const void* Data,
    uint16_t Count)
{
    if (!bCompute)
        return false;
    return SetUniformBinding(nullptr, &Pass, Name, Data, Count);
}

bool FShaderProgram::BindTextureBinding(
    FRenderPass* GraphicsPass,
    FComputePass* ComputePass,
    const char* Name,
    FTexture& Texture)
{
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || (Parameter->Kind != ERenderShaderParameterKind::Texture
            && Parameter->Kind != ERenderShaderParameterKind::Sampler)
        || Parameter->BindingSlot > 0xFFu)
    {
        return false;
    }

    FShaderUniform* Binding = FindTextureBinding(Name);
    if (!Binding || !Binding->IsValid())
        return false;

    if (GraphicsPass)
        GraphicsPass->BindTexture(static_cast<uint8_t>(Parameter->BindingSlot), *Binding, Texture);
    else
        ComputePass->BindTexture(static_cast<uint8_t>(Parameter->BindingSlot), *Binding, Texture);
    return true;
}

bool FShaderProgram::BindTexture(
    FRenderPass& Pass,
    const char* Name,
    FTexture& Texture)
{
    if (bCompute)
        return false;
    return BindTextureBinding(&Pass, nullptr, Name, Texture);
}

bool FShaderProgram::BindTexture(
    FComputePass& Pass,
    const char* Name,
    FTexture& Texture)
{
    if (!bCompute)
        return false;
    return BindTextureBinding(nullptr, &Pass, Name, Texture);
}

bool FShaderProgram::BindStorageBuffer(
    FComputePass& Pass,
    const char* Name,
    FStorageBuffer& Buffer,
    ERHIAccess Access)
{
    if (!bCompute || !Buffer.IsValid())
        return false;

    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || Parameter->Kind != ERenderShaderParameterKind::StorageBuffer
        || Parameter->BindingSlot > 0xFFu)
    {
        return false;
    }

    // A read-only allocation can only be bound as a read resource. Preserve
    // caller intent when it is compatible with the buffer allocation.
    const FRHIStorageBufferDesc& BufferDesc = Buffer.GetDesc();
    if (BufferDesc.Access != ERHIAccess::ReadWrite && Access != BufferDesc.Access)
        Access = BufferDesc.Access;

    return Pass.BindStorageBuffer(
        static_cast<uint8_t>(Parameter->BindingSlot), Buffer, Access);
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

FComputePass::~FComputePass()
{
    Destroy();
}

bool FComputePass::Create(IRHIDevice& InDevice, const char* DebugName)
{
    Destroy();
    if (!InDevice.IsInitialized())
        return false;
    Resource = InDevice.CreateComputePass(DebugName);
    if (!Resource.IsValid())
        return false;
    Device = &InDevice;
    return true;
}

void FComputePass::Destroy()
{
    Resource.Reset();
    Device = nullptr;
}

bool FComputePass::IsValid() const
{
    return Device != nullptr && Resource.IsValid();
}

bool FComputePass::Begin()
{
    return IsValid() && Resource->Begin();
}

bool FComputePass::BindProgram(FShaderProgram& Program)
{
    if (!IsValid() || !Program.IsCompute() || !Program.IsValid()
        || !Program.ComputeResource.IsValid())
    {
        return false;
    }
    return Resource->BindProgram(*Program.ComputeResource);
}

bool FComputePass::BindStorageBuffer(
    uint8_t Binding,
    FStorageBuffer& Buffer,
    ERHIAccess Access)
{
    if (!IsValid() || !Buffer.IsValid() || !Buffer.Resource.IsValid())
        return false;
    return Resource->BindStorageBuffer(Binding, *Buffer.Resource, Access);
}

bool FComputePass::BindStorageTexture(
    uint8_t Binding,
    FTexture& Texture,
    ERHIAccess Access)
{
    IRHITexture* RHITexture = Texture.GetRHITexture();
    if (!IsValid() || !Texture.IsValid() || !RHITexture)
        return false;
    return Resource->BindStorageTexture(Binding, *RHITexture, Access);
}

bool FComputePass::SetUniform(FShaderUniform& Uniform, const void* Data, uint16_t Count)
{
    if (!IsValid() || !Uniform.Resource.IsValid() || !Data || Count == 0)
        return false;
    return Resource->SetUniform(*Uniform.Resource, Data, Count);
}

bool FComputePass::BindTexture(uint8_t Stage, FShaderUniform& Sampler, FTexture& Texture)
{
    IRHITexture* RHITexture = Texture.GetRHITexture();
    if (!IsValid() || !Sampler.Resource.IsValid() || !RHITexture)
        return false;
    return Resource->BindTexture(Stage, *Sampler.Resource, *RHITexture);
}

bool FComputePass::Dispatch(uint32_t GroupCountX, uint32_t GroupCountY, uint32_t GroupCountZ)
{
    return IsValid() && Resource->Dispatch(GroupCountX, GroupCountY, GroupCountZ);
}

void FComputePass::End()
{
    if (Resource.IsValid())
        Resource->End();
}
