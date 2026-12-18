#include "RenderCore/GPUResources.h"
#include "RenderCore/Texture.h"
#include "RenderCore/RenderTargetResource.h"

#include <cstdint>
#include <limits>

namespace
{
    ERHIResourceBindingType ToBindingType(ERenderShaderParameterKind Kind)
    {
        switch (Kind)
        {
        case ERenderShaderParameterKind::Uniform:
        case ERenderShaderParameterKind::UniformBuffer:
            return ERHIResourceBindingType::ConstantBuffer;
        case ERenderShaderParameterKind::Texture:
            return ERHIResourceBindingType::SampledTexture;
        case ERenderShaderParameterKind::Sampler:
            return ERHIResourceBindingType::Sampler;
        case ERenderShaderParameterKind::StorageTexture:
            return ERHIResourceBindingType::StorageTexture;
        case ERenderShaderParameterKind::StorageBuffer:
            return ERHIResourceBindingType::StorageBuffer;
        default:
            return ERHIResourceBindingType::ConstantBuffer;
        }
    }

    bool IsUniformParameter(ERenderShaderParameterKind Kind)
    {
        return Kind == ERenderShaderParameterKind::Uniform
            || Kind == ERenderShaderParameterKind::UniformBuffer;
    }
}

bool FVertexBuffer::Create(IRHIDevice& Device, const FRHIVertexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDesc.IsValid() || !InDesc.Layout.IsValid() || !InitialData)
        return false;
    Desc = InDesc;
    Desc.Usage = ERHIBufferUsageFlags::Vertex;
    Resource = Device.CreateBuffer(Desc, InitialData);
    if (!Resource.IsValid() || !Resource->IsValid())
    {
        Destroy();
        return false;
    }
    return true;
}
void FVertexBuffer::Destroy() { Resource.Reset(); Desc = FRHIVertexBufferDesc(); }
bool FVertexBuffer::IsValid() const { return Resource.IsValid() && Resource->IsValid(); }
FRHIBufferView FVertexBuffer::GetView() const
{
    FRHIBufferView View;
    View.Buffer = Resource.Get();
    View.Size = Desc.Size;
    View.Stride = Desc.Layout.Stride;
    return View;
}

bool FIndexBuffer::Create(IRHIDevice& Device, const FRHIIndexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDesc.Size || !InitialData)
        return false;
    Desc = InDesc;
    Desc.Usage = ERHIBufferUsageFlags::Index;
    Resource = Device.CreateBuffer(Desc, InitialData);
    if (!Resource.IsValid() || !Resource->IsValid())
    {
        Destroy();
        return false;
    }
    return true;
}
void FIndexBuffer::Destroy() { Resource.Reset(); Desc = FRHIIndexBufferDesc(); }
bool FIndexBuffer::IsValid() const { return Resource.IsValid() && Resource->IsValid(); }
FRHIBufferView FIndexBuffer::GetView() const
{
    FRHIBufferView View;
    View.Buffer = Resource.Get();
    View.Size = Desc.Size;
    return View;
}

bool FStorageBuffer::Create(IRHIDevice& Device, const FRHIStorageBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDesc.IsValid())
        return false;
    Desc = InDesc;
    Desc.Usage = ERHIBufferUsageFlags::Storage
        | ERHIBufferUsageFlags::TransferSource
        | ERHIBufferUsageFlags::TransferDestination;
    Resource = Device.CreateBuffer(Desc, InitialData);
    if (!Resource.IsValid() || !Resource->IsValid())
    {
        Destroy();
        return false;
    }
    return true;
}
void FStorageBuffer::Destroy() { Resource.Reset(); Desc = FRHIStorageBufferDesc(); }
bool FStorageBuffer::IsValid() const { return Resource.IsValid() && Resource->IsValid(); }
bool FStorageBuffer::Update(uint32_t Offset, const void* Data, uint32_t Size)
{
    return IsValid() && Data && Size
        && static_cast<uint64_t>(Offset) + Size <= Desc.Size
        && Resource->Update(Offset, Data, Size);
}
bool FStorageBuffer::Readback(uint32_t Offset, void* Data, uint32_t Size)
{
    return IsValid() && Data && Size
        && static_cast<uint64_t>(Offset) + Size <= Desc.Size
        && Resource->Readback(Offset, Data, Size);
}

bool FShaderUniform::Create(const FShaderUniformDesc& InDesc)
{
    Destroy();
    if (!InDesc.IsValid())
        return false;
    Desc = InDesc;
    return true;
}
void FShaderUniform::Destroy() { Desc = FShaderUniformDesc(); }
bool FShaderUniform::IsValid() const { return Desc.IsValid(); }

bool FShaderProgram::Create(
    IRHIDevice& Device,
    const FRHIShaderModuleDesc& VertexDesc,
    const FRHIShaderModuleDesc& FragmentDesc,
    const TArray<FShaderProgramParameter>& InParameters)
{
    Destroy();
    if (!VertexDesc.IsValid() || !FragmentDesc.IsValid()
        || VertexDesc.Stage != ERHIShaderStage::Vertex
        || FragmentDesc.Stage != ERHIShaderStage::Fragment)
        return false;
    VertexShader = Device.CreateShaderModule(VertexDesc);
    FragmentShader = Device.CreateShaderModule(FragmentDesc);
    if (!VertexShader.IsValid() || !FragmentShader.IsValid()
        || !CreateBindings(Device, InParameters))
    {
        Destroy();
        return false;
    }
    bCompute = false;
    return true;
}

bool FShaderProgram::Create(
    IRHIDevice& Device,
    const FRHIShaderModuleDesc& ComputeDesc,
    const uint32_t InThreadGroupSize[3],
    const TArray<FShaderProgramParameter>& InParameters)
{
    Destroy();
    if (!ComputeDesc.IsValid() || ComputeDesc.Stage != ERHIShaderStage::Compute)
        return false;
    ComputeShader = Device.CreateShaderModule(ComputeDesc);
    if (!ComputeShader.IsValid())
    {
        Destroy();
        return false;
    }
    bCompute = true;
    for (uint32_t Index = 0; Index < 3; ++Index)
        ThreadGroupSize[Index] = InThreadGroupSize && InThreadGroupSize[Index] ? InThreadGroupSize[Index] : 1;
    if (!CreateBindings(Device, InParameters))
    {
        Destroy();
        return false;
    }
    return true;
}

bool FShaderProgram::CreateBindings(
    IRHIDevice& Device,
    const TArray<FShaderProgramParameter>& InParameters)
{
    Parameters = InParameters;
    uint32_t LayoutCount = 0;
    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (!Parameter.bUsed || Parameter.Name.IsEmpty())
            continue;
        if (Parameter.BindingIndex == std::numeric_limits<uint32_t>::max())
            return false;
        if (Parameter.BindingIndex + 1 > LayoutCount)
            LayoutCount = Parameter.BindingIndex + 1;
    }

    TArray<FRHIResourceLayoutDesc> LayoutDescs;
    for (uint32_t SetIndex = 0; SetIndex < LayoutCount; ++SetIndex)
    {
        FRHIResourceLayoutDesc& LayoutDesc = LayoutDescs.Emplace();
        LayoutDesc.DebugName = "ShaderProgramLayout";
    }

    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (!Parameter.bUsed || Parameter.Name.IsEmpty())
            continue;

        FRHIResourceLayoutDesc& LayoutDesc =
            LayoutDescs[static_cast<int32_t>(Parameter.BindingIndex)];
        const ERHIResourceBindingType Type = ToBindingType(Parameter.Kind);
        const uint32_t ArrayCount = Parameter.ArrayCount ? Parameter.ArrayCount : 1;

        FRHIResourceBindingDesc* ExistingBinding = nullptr;
        for (FRHIResourceBindingDesc& Binding : LayoutDesc.Bindings)
        {
            if (Binding.Binding == Parameter.BindingSlot)
            {
                ExistingBinding = &Binding;
                break;
            }
        }
        if (ExistingBinding)
        {
            if (ExistingBinding->Type != Type || ExistingBinding->ArrayCount != ArrayCount)
                return false;
            ExistingBinding->StageMask |= Parameter.StageMask;
        }
        else
        {
            FRHIResourceBindingDesc Binding;
            Binding.Binding = Parameter.BindingSlot;
            Binding.Type = Type;
            Binding.StageMask = Parameter.StageMask;
            Binding.ArrayCount = ArrayCount;
            LayoutDesc.Bindings.Add(Binding);
        }

        if (IsUniformParameter(Parameter.Kind))
        {
            FUniformBuffer* Buffer = nullptr;
            for (FUniformBuffer& Existing : UniformBuffers)
            {
                if (Existing.SetIndex == Parameter.BindingIndex
                    && Existing.Binding == Parameter.BindingSlot)
                {
                    Buffer = &Existing;
                    break;
                }
            }
            if (!Buffer)
            {
                Buffer = &UniformBuffers.Emplace();
                Buffer->SetIndex = Parameter.BindingIndex;
                Buffer->Binding = Parameter.BindingSlot;
            }

            const uint64_t RequiredSize64 =
                static_cast<uint64_t>(Parameter.Offset) + Parameter.Size;
            if (RequiredSize64 > std::numeric_limits<uint32_t>::max())
                return false;
            const uint32_t RequiredSize =
                RequiredSize64 > 0 ? static_cast<uint32_t>(RequiredSize64) : 256u;
            if (Buffer->Size < RequiredSize)
                Buffer->Size = RequiredSize;

            FNamedUniform& Named = NamedUniforms.Emplace();
            Named.Name = Parameter.Name;
            Named.SetIndex = Parameter.BindingIndex;
            Named.Binding = Parameter.BindingSlot;
            Named.Offset = Parameter.Offset;
            Named.Size = Parameter.Size;

            FShaderUniformDesc UniformDesc;
            UniformDesc.Name = Parameter.Name;
            UniformDesc.Count = static_cast<uint16_t>(ArrayCount);
            if (!Named.Uniform.Create(UniformDesc))
                return false;
        }
        else
        {
            bool bExists = false;
            for (const FResourceBinding& Existing : ResourceBindings)
            {
                if (Existing.SetIndex == Parameter.BindingIndex
                    && Existing.Binding == Parameter.BindingSlot)
                {
                    bExists = true;
                    break;
                }
            }
            if (!bExists)
            {
                FResourceBinding Resource;
                Resource.Name = Parameter.Name;
                Resource.Type = Type;
                Resource.SetIndex = Parameter.BindingIndex;
                Resource.Binding = Parameter.BindingSlot;
                ResourceBindings.Add(Resource);
            }
        }
    }

    for (uint32_t SetIndex = 0; SetIndex < LayoutCount; ++SetIndex)
    {
        TUniquePtr<IRHIResourceLayout> Layout =
            Device.CreateResourceLayout(LayoutDescs[static_cast<int32_t>(SetIndex)]);
        if (!Layout.IsValid() || !Layout->IsValid())
            return false;
        ResourceLayouts.Add(TUniquePtr<IRHIResourceLayout>(Layout.Release()));
    }

    for (FUniformBuffer& Buffer : UniformBuffers)
    {
        FRHIBufferCreateDesc Desc;
        Desc.Size = Buffer.Size;
        Desc.Usage = ERHIBufferUsageFlags::Constant | ERHIBufferUsageFlags::TransferDestination;
        Desc.bHostVisible = true;
        Desc.bHostCoherent = true;
        Desc.DebugName = "ShaderConstants";
        TArray<uint8_t> Zeroes;
        Zeroes.resize(Buffer.Size);
        Buffer.Resource = Device.CreateBuffer(Desc, Zeroes.GetData());
        if (!Buffer.Resource.IsValid() || !Buffer.Resource->IsValid())
            return false;
    }
    return true;
}

void FShaderProgram::Destroy()
{
    UniformBuffers.Empty();
    ResourceBindings.Empty();
    NamedUniforms.Empty();
    Parameters.Empty();
    VertexShader.Reset();
    FragmentShader.Reset();
    ComputeShader.Reset();
    ResourceLayouts.Empty();
    GraphicsPipeline.Reset();
    ComputePipeline.Reset();
    ThreadGroupSize[0] = ThreadGroupSize[1] = ThreadGroupSize[2] = 1;
    bCompute = false;
}

bool FShaderProgram::IsValid() const
{
    const bool bHasShader = bCompute
        ? ComputeShader.IsValid()
        : VertexShader.IsValid() && FragmentShader.IsValid();
    if (!bHasShader)
        return false;
    for (const TUniquePtr<IRHIResourceLayout>& Layout : ResourceLayouts)
    {
        if (!Layout.IsValid() || !Layout->IsValid())
            return false;
    }
    return true;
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

const FShaderProgramParameter* FShaderProgram::FindParameter(
    ERHIShaderStage Stage,
    const char* Name) const
{
    if (!Name || !Name[0])
        return nullptr;
    const uint8_t StageMask = RHIShaderStageBit(Stage);
    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (Parameter.Name == Name
            && (Parameter.StageMask == 0 || (Parameter.StageMask & StageMask) != 0))
            return &Parameter;
    }
    return nullptr;
}

FShaderUniform* FShaderProgram::FindUniformBinding(const char* Name)
{
    if (!Name || !Name[0])
        return nullptr;
    for (FNamedUniform& Binding : NamedUniforms)
        if (Binding.Name == Name)
            return &Binding.Uniform;
    return nullptr;
}

FShaderUniform* FShaderProgram::FindTextureBinding(const char* Name)
{
    if (!Name || !Name[0])
        return nullptr;
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (Parameter && Parameter->Kind == ERenderShaderParameterKind::Sampler)
    {
        for (const FShaderProgramParameter& Candidate : Parameters)
        {
            if (Candidate.Kind == ERenderShaderParameterKind::Texture
                && Candidate.BindingIndex == Parameter->BindingIndex
                && Candidate.BindingSlot == Parameter->BindingSlot)
                return FindUniformBinding(Candidate.Name.CStr());
        }
    }
    return FindUniformBinding(Name);
}

bool FShaderProgram::SetUniformData(const char* Name, const void* Data, uint16_t Count)
{
    if (!Data || Count == 0)
        return false;
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed || !IsUniformParameter(Parameter->Kind)
        || Count > (Parameter->ArrayCount ? Parameter->ArrayCount : 1))
        return false;

    FUniformBuffer* Buffer = nullptr;
    for (FUniformBuffer& Candidate : UniformBuffers)
    {
        if (Candidate.SetIndex == Parameter->BindingIndex
            && Candidate.Binding == Parameter->BindingSlot)
        {
            Buffer = &Candidate;
            break;
        }
    }
    if (!Buffer || !Buffer->Resource.IsValid())
        return false;

    uint64_t Size = Parameter->Size;
    if (Parameter->ArrayCount > 1)
        Size = (Size / Parameter->ArrayCount) * Count;
    if (Size == 0 || static_cast<uint64_t>(Parameter->Offset) + Size > Buffer->Size)
        return false;
    return Buffer->Resource->Update(Parameter->Offset, Data, Size);
}

bool FShaderProgram::SetTextureResource(const char* Name, FTexture& Texture)
{
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || (Parameter->Kind != ERenderShaderParameterKind::Texture
            && Parameter->Kind != ERenderShaderParameterKind::Sampler
            && Parameter->Kind != ERenderShaderParameterKind::StorageTexture)
        || !Texture.IsValid())
        return false;

    bool bBound = false;
    for (FResourceBinding& Binding : ResourceBindings)
    {
        if (Binding.SetIndex == Parameter->BindingIndex
            && Binding.Binding == Parameter->BindingSlot
            && (Binding.Type == ERHIResourceBindingType::SampledTexture
                || Binding.Type == ERHIResourceBindingType::Sampler
                || Binding.Type == ERHIResourceBindingType::StorageTexture))
        {
            Binding.Texture = &Texture;
            bBound = true;
        }
    }
    return bBound;
}

bool FShaderProgram::SetStorageBufferResource(const char* Name, FStorageBuffer& Buffer)
{
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || Parameter->Kind != ERenderShaderParameterKind::StorageBuffer
        || !Buffer.IsValid())
        return false;

    for (FResourceBinding& Binding : ResourceBindings)
    {
        if (Binding.SetIndex == Parameter->BindingIndex
            && Binding.Binding == Parameter->BindingSlot
            && Binding.Type == ERHIResourceBindingType::StorageBuffer)
        {
            Binding.StorageBuffer = &Buffer;
            return true;
        }
    }
    return false;
}

TArray<TUniquePtr<IRHIBindingSet>> FShaderProgram::CreateBindingSets(IRHIDevice& Device)
{
    TArray<TUniquePtr<IRHIBindingSet>> BindingSets;
    for (uint32_t SetIndex = 0; SetIndex < static_cast<uint32_t>(ResourceLayouts.Num()); ++SetIndex)
    {
        IRHIResourceLayout* Layout =
            ResourceLayouts[static_cast<int32_t>(SetIndex)].Get();
        if (!Layout)
            return TArray<TUniquePtr<IRHIBindingSet>>();

        FRHIBindingSetDesc Desc;
        Desc.Layout = Layout;
        Desc.DebugName = "ShaderProgramBindings";

        for (const FUniformBuffer& Buffer : UniformBuffers)
        {
            if (Buffer.SetIndex != SetIndex)
                continue;
            FRHIBindingResource Resource;
            Resource.Binding = Buffer.Binding;
            Resource.Buffer = Buffer.Resource.Get();
            Resource.BufferSize = Buffer.Size;
            Desc.Resources.Add(Resource);
        }

        for (const FResourceBinding& Binding : ResourceBindings)
        {
            if (Binding.SetIndex != SetIndex)
                continue;
            FRHIBindingResource Resource;
            Resource.Binding = Binding.Binding;
            if (Binding.Type == ERHIResourceBindingType::SampledTexture
                || Binding.Type == ERHIResourceBindingType::StorageTexture)
            {
                if (!Binding.Texture || !Binding.Texture->GetRHITextureView())
                    return TArray<TUniquePtr<IRHIBindingSet>>();
                Resource.Texture = Binding.Texture->GetRHITextureView();
            }
            else if (Binding.Type == ERHIResourceBindingType::Sampler)
            {
                if (!Binding.Texture || !Binding.Texture->GetRHISampler())
                    return TArray<TUniquePtr<IRHIBindingSet>>();
                Resource.Sampler = Binding.Texture->GetRHISampler();
            }
            else if (Binding.Type == ERHIResourceBindingType::StorageBuffer)
            {
                if (!Binding.StorageBuffer || !Binding.StorageBuffer->Resource.IsValid())
                    return TArray<TUniquePtr<IRHIBindingSet>>();
                Resource.Buffer = Binding.StorageBuffer->Resource.Get();
                Resource.BufferSize = Binding.StorageBuffer->Desc.Size;
            }
            Desc.Resources.Add(Resource);
        }

        TUniquePtr<IRHIBindingSet> BindingSet = Device.CreateBindingSet(Desc);
        if (!BindingSet.IsValid() || !BindingSet->IsValid())
            return TArray<TUniquePtr<IRHIBindingSet>>();
        BindingSets.Add(TUniquePtr<IRHIBindingSet>(BindingSet.Release()));
    }
    return BindingSets;
}

bool FShaderProgram::SetUniform(FRenderPass&, const char* Name, const void* Data, uint16_t Count)
{
    return !bCompute && SetUniformData(Name, Data, Count);
}
bool FShaderProgram::BindTexture(FRenderPass& Pass, const char* Name, FTexture& Texture)
{
    return !bCompute && SetTextureResource(Name, Texture) && Pass.RefreshProgramBindings(*this);
}
bool FShaderProgram::SetUniform(FComputePass&, const char* Name, const void* Data, uint16_t Count)
{
    return bCompute && SetUniformData(Name, Data, Count);
}
bool FShaderProgram::BindTexture(FComputePass& Pass, const char* Name, FTexture& Texture)
{
    return bCompute && SetTextureResource(Name, Texture) && Pass.RefreshProgramBindings(*this);
}
bool FShaderProgram::BindStorageBuffer(FComputePass& Pass, const char* Name, FStorageBuffer& Buffer)
{
    return bCompute && SetStorageBufferResource(Name, Buffer) && Pass.RefreshProgramBindings(*this);
}

FComputePass::~FComputePass() { Destroy(); }

bool FComputePass::Create(IRHIDevice& InDevice, const char*)
{
    Destroy();
    if (!InDevice.IsInitialized())
        return false;
    Device = &InDevice;
    Queue = InDevice.GetCommandQueue(ERHICommandQueueType::Compute);
    if (!Queue)
        Queue = InDevice.GetCommandQueue(ERHICommandQueueType::Graphics);
    if (!Queue)
    {
        Destroy();
        return false;
    }

    Allocator = InDevice.CreateCommandAllocator(ERHICommandQueueType::Compute);
    if (!Allocator.IsValid())
    {
        Destroy();
        return false;
    }
    CommandList = InDevice.CreateCommandList(ERHICommandQueueType::Compute, *Allocator);
    Fence = InDevice.CreateFence();
    if (!CommandList.IsValid() || !Fence.IsValid())
    {
        Destroy();
        return false;
    }
    return true;
}

void FComputePass::Destroy()
{
    BindingSets.Empty();
    Pipeline.Reset();
    CommandList.Reset();
    Allocator.Reset();
    Fence.Reset();
    Device = nullptr;
    Queue = nullptr;
    Program = nullptr;
    FenceValue = 0;
}
bool FComputePass::IsValid() const
{
    return Device && Queue && Allocator.IsValid() && CommandList.IsValid() && Fence.IsValid();
}
bool FComputePass::Begin()
{
    if (!IsValid())
        return false;
    if (FenceValue && !RHIIsSuccess(Fence->Wait(FenceValue, UINT64_MAX)))
        return false;
    if (!Allocator->Reset())
        return false;
    Program = nullptr;
    Pipeline.Reset();
    BindingSets.Empty();
    return CommandList->Begin();
}
bool FComputePass::BindProgram(FShaderProgram& InProgram)
{
    if (!IsValid() || !InProgram.IsCompute() || !InProgram.IsValid())
        return false;
    FRHIComputePipelineDesc Desc;
    Desc.ComputeShader = InProgram.ComputeShader.Get();
    for (const TUniquePtr<IRHIResourceLayout>& Layout : InProgram.ResourceLayouts)
        Desc.ResourceLayouts.Add(Layout.Get());
    Desc.DebugName = "RenderCoreComputePipeline";

    Pipeline = Device->CreateComputePipeline(Desc);
    if (!Pipeline.IsValid() || !Pipeline->IsValid()
        || !CommandList->SetComputePipeline(*Pipeline))
    {
        Pipeline.Reset();
        return false;
    }
    Program = &InProgram;
    RefreshProgramBindings(InProgram);
    return true;
}
bool FComputePass::RefreshProgramBindings(FShaderProgram& InProgram)
{
    if (!IsValid() || Program != &InProgram)
        return false;
    BindingSets = InProgram.CreateBindingSets(*Device);
    if (BindingSets.Num() != InProgram.ResourceLayouts.Num())
        return false;
    for (uint32_t SetIndex = 0; SetIndex < static_cast<uint32_t>(BindingSets.Num()); ++SetIndex)
    {
        TUniquePtr<IRHIBindingSet>& BindingSet = BindingSets[static_cast<int32_t>(SetIndex)];
        if (!BindingSet.IsValid()
            || !CommandList->SetBindingSet(SetIndex, *BindingSet))
            return false;
    }
    return true;
}
bool FComputePass::BindStorageBuffer(uint32_t SetIndex, uint32_t Binding, FStorageBuffer& Buffer, ERHIAccess)
{
    if (!Program || !Buffer.IsValid())
        return false;
    for (const FShaderProgramParameter& Parameter : Program->Parameters)
    {
        if (Parameter.Kind == ERenderShaderParameterKind::StorageBuffer
            && Parameter.BindingIndex == SetIndex && Parameter.BindingSlot == Binding)
        {
            return Program->SetStorageBufferResource(Parameter.Name.CStr(), Buffer)
                && RefreshProgramBindings(*Program);
        }
    }
    return false;
}
bool FComputePass::BindStorageTexture(uint32_t SetIndex, uint32_t Binding, FTexture& Texture, ERHIAccess)
{
    if (!Program || !Texture.IsValid())
        return false;
    for (const FShaderProgramParameter& Parameter : Program->Parameters)
    {
        if (Parameter.Kind == ERenderShaderParameterKind::StorageTexture
            && Parameter.BindingIndex == SetIndex && Parameter.BindingSlot == Binding)
        {
            return Program->SetTextureResource(Parameter.Name.CStr(), Texture)
                && RefreshProgramBindings(*Program);
        }
    }
    return false;
}
bool FComputePass::SetUniform(FShaderUniform& Uniform, const void* Data, uint16_t Count)
{
    return Program && Uniform.IsValid()
        && Program->SetUniform(*this, Uniform.GetDesc().Name.CStr(), Data, Count);
}
bool FComputePass::BindTexture(uint8_t, FShaderUniform& Sampler, FTexture& Texture)
{
    return Program && Sampler.IsValid()
        && Program->BindTexture(*this, Sampler.GetDesc().Name.CStr(), Texture);
}
bool FComputePass::Dispatch(uint32_t X, uint32_t Y, uint32_t Z)
{
    return IsValid() && Program && Pipeline.IsValid()
        && CommandList->Dispatch(X, Y, Z);
}
void FComputePass::End()
{
    if (!IsValid() || !CommandList->End())
        return;
    FRHIQueueSubmitDesc Desc;
    Desc.CommandLists.Add(CommandList.Get());
    FRHIQueueFencePoint Signal;
    Signal.Fence = Fence.Get();
    Signal.Value = FenceValue + 1;
    Desc.Signals.Add(Signal);
    if (RHIIsSuccess(Queue->Submit(Desc)))
        FenceValue = Signal.Value;
}
