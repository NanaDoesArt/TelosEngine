#include "RenderCore/GPUResources.h"
#include "RenderCore/Texture.h"
#include "RenderCore/RenderTargetResource.h"

namespace
{
    ERHIResourceBindingType ToBindingType(ERenderShaderParameterKind Kind)
    {
        switch (Kind)
        {
        case ERenderShaderParameterKind::Uniform:
        case ERenderShaderParameterKind::UniformBuffer: return ERHIResourceBindingType::ConstantBuffer;
        case ERenderShaderParameterKind::Texture: return ERHIResourceBindingType::SampledTexture;
        case ERenderShaderParameterKind::Sampler: return ERHIResourceBindingType::Sampler;
        case ERenderShaderParameterKind::StorageTexture: return ERHIResourceBindingType::StorageTexture;
        case ERenderShaderParameterKind::StorageBuffer: return ERHIResourceBindingType::StorageBuffer;
        default: return ERHIResourceBindingType::ConstantBuffer;
        }
    }
}

bool FVertexBuffer::Create(IRHIDevice& Device, const FRHIVertexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (InDesc.Size == 0 || !InDesc.Layout.IsValid() || !InitialData) return false;
    Desc = InDesc;
    Desc.Usage = ERHIBufferUsageFlags::Vertex;
    Resource = Device.CreateBuffer(Desc, InitialData);
    if (!Resource.IsValid() || !Resource->IsValid()) { Destroy(); return false; }
    return true;
}
void FVertexBuffer::Destroy() { Resource.Reset(); Desc = FRHIVertexBufferDesc(); }
bool FVertexBuffer::IsValid() const { return Resource.IsValid() && Resource->IsValid(); }
FRHIBufferView FVertexBuffer::GetView() const
{
    FRHIBufferView V; V.Buffer = Resource.Get(); V.Size = Desc.Size; V.Stride = Desc.Layout.Stride; return V;
}

bool FIndexBuffer::Create(IRHIDevice& Device, const FRHIIndexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDesc.Size || !InitialData) return false;
    Desc = InDesc;
    Desc.Usage = ERHIBufferUsageFlags::Index;
    Resource = Device.CreateBuffer(Desc, InitialData);
    if (!Resource.IsValid() || !Resource->IsValid()) { Destroy(); return false; }
    return true;
}
void FIndexBuffer::Destroy() { Resource.Reset(); Desc = FRHIIndexBufferDesc(); }
bool FIndexBuffer::IsValid() const { return Resource.IsValid() && Resource->IsValid(); }
FRHIBufferView FIndexBuffer::GetView() const
{
    FRHIBufferView V; V.Buffer = Resource.Get(); V.Size = Desc.Size; return V;
}

bool FStorageBuffer::Create(IRHIDevice& Device, const FRHIStorageBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDesc.IsValid()) return false;
    Desc = InDesc;
    Desc.Usage = ERHIBufferUsageFlags::Storage | ERHIBufferUsageFlags::TransferSource | ERHIBufferUsageFlags::TransferDestination;
    Resource = Device.CreateBuffer(Desc, InitialData);
    if (!Resource.IsValid() || !Resource->IsValid()) { Destroy(); return false; }
    return true;
}
void FStorageBuffer::Destroy() { Resource.Reset(); Desc = FRHIStorageBufferDesc(); }
bool FStorageBuffer::IsValid() const { return Resource.IsValid() && Resource->IsValid(); }
bool FStorageBuffer::Update(uint32_t Offset, const void* Data, uint32_t Size)
{
    return IsValid() && Data && Size && static_cast<uint64_t>(Offset) + Size <= Desc.Size && Resource->Update(Offset, Data, Size);
}
bool FStorageBuffer::Readback(uint32_t Offset, void* Data, uint32_t Size)
{
    return IsValid() && Data && Size && static_cast<uint64_t>(Offset) + Size <= Desc.Size && Resource->Readback(Offset, Data, Size);
}

bool FShaderUniform::Create(IRHIDevice&, const FShaderUniformDesc& D)
{
    Destroy(); if (!D.IsValid()) return false; Desc = D; return true;
}
void FShaderUniform::Destroy() { Desc = FShaderUniformDesc(); }
bool FShaderUniform::IsValid() const { return Desc.IsValid(); }

bool FShaderProgram::Create(IRHIDevice& Device, const FRHIShaderModuleDesc& V,
    const FRHIShaderModuleDesc& F, const TArray<FShaderProgramParameter>& P)
{
    Destroy();
    if (!V.IsValid() || !F.IsValid() || V.Stage != ERHIShaderStage::Vertex || F.Stage != ERHIShaderStage::Fragment) return false;
    VertexShader = Device.CreateShaderModule(V);
    FragmentShader = Device.CreateShaderModule(F);
    if (!VertexShader.IsValid() || !FragmentShader.IsValid() || !CreateBindings(Device, P)) { Destroy(); return false; }
    bCompute = false; return true;
}
bool FShaderProgram::Create(IRHIDevice& Device, const FRHIShaderModuleDesc& C,
    const uint32_t GroupSize[3], const TArray<FShaderProgramParameter>& P)
{
    Destroy();
    if (!C.IsValid() || C.Stage != ERHIShaderStage::Compute) return false;
    ComputeShader = Device.CreateShaderModule(C);
    if (!ComputeShader.IsValid()) { Destroy(); return false; }
    bCompute = true;
    for (uint32_t I=0; I<3; ++I) ThreadGroupSize[I] = GroupSize && GroupSize[I] ? GroupSize[I] : 1;
    if (!CreateBindings(Device, P)) { Destroy(); return false; }
    return true;
}

bool FShaderProgram::CreateBindings(IRHIDevice& Device, const TArray<FShaderProgramParameter>& InParameters)
{
    Parameters = InParameters;
    FRHIResourceLayoutDesc LayoutDesc;
    LayoutDesc.DebugName = "ShaderProgramLayout";
    for (const FShaderProgramParameter& P : Parameters)
    {
        if (!P.bUsed || P.Name.IsEmpty()) continue;
        if (P.BindingIndex != 0) return false;
        const ERHIResourceBindingType Type = ToBindingType(P.Kind);
        bool bFound = false;
        for (FRHIResourceBindingDesc& Existing : LayoutDesc.Bindings)
        {
            if (Existing.Binding != P.BindingSlot) continue;
            if (Existing.Type != Type) return false;
            Existing.StageMask |= P.StageMask;
            bFound = true; break;
        }
        if (!bFound)
        {
            FRHIResourceBindingDesc B;
            B.Binding = P.BindingSlot; B.Type = Type; B.StageMask = P.StageMask;
            B.ArrayCount = P.ArrayCount ? P.ArrayCount : 1;
            LayoutDesc.Bindings.Add(B);
        }

        FResourceBinding Resource;
        Resource.Name = P.Name; Resource.Type = Type; Resource.Binding = P.BindingSlot;
        ResourceBindings.Add(Resource);

        if (P.Kind == ERenderShaderParameterKind::Uniform || P.Kind == ERenderShaderParameterKind::UniformBuffer)
        {
            uint32_t Required = P.Offset + P.Size;
            if (!Required) Required = 256;
            FUniformBuffer* Buffer = nullptr;
            for (FUniformBuffer& Existing : UniformBuffers)
                if (Existing.Binding == P.BindingSlot) { Buffer = &Existing; break; }
            if (!Buffer) { Buffer = &UniformBuffers.Emplace(); Buffer->Binding = P.BindingSlot; }
            if (Required > Buffer->Size) Buffer->Size = Required;
            FNamedUniform& Named = NamedUniforms.Emplace();
            Named.Binding = P.BindingSlot; Named.Offset = P.Offset; Named.Size = P.Size;
            FShaderUniformDesc D; D.Name = P.Name.CStr(); D.Count = P.ArrayCount ? P.ArrayCount : 1;
            if (!Named.Uniform.Create(Device, D)) return false;
        }
    }

    ResourceLayout = Device.CreateResourceLayout(LayoutDesc);
    if (!ResourceLayout.IsValid() || !ResourceLayout->IsValid()) return false;
    for (FUniformBuffer& Buffer : UniformBuffers)
    {
        FRHIBufferCreateDesc D;
        D.Size = Buffer.Size;
        D.Usage = ERHIBufferUsageFlags::Constant | ERHIBufferUsageFlags::TransferDestination;
        D.bHostVisible = true; D.bHostCoherent = true; D.DebugName = "ShaderConstants";
        TArray<uint8_t> Zeroes; Zeroes.resize(Buffer.Size);
        Buffer.Resource = Device.CreateBuffer(D, Zeroes.GetData());
        if (!Buffer.Resource.IsValid() || !Buffer.Resource->IsValid()) return false;
    }
    return true;
}

void FShaderProgram::Destroy()
{
    UniformBuffers.Empty(); ResourceBindings.Empty(); NamedUniforms.Empty(); Parameters.Empty();
    VertexShader.Reset(); FragmentShader.Reset(); ComputeShader.Reset(); ResourceLayout.Reset();
    GraphicsPipeline.Reset(); ComputePipeline.Reset();
    ThreadGroupSize[0]=ThreadGroupSize[1]=ThreadGroupSize[2]=1; bCompute=false;
}
bool FShaderProgram::IsValid() const
{
    return bCompute ? (ComputeShader.IsValid() && ResourceLayout.IsValid())
        : (VertexShader.IsValid() && FragmentShader.IsValid() && ResourceLayout.IsValid());
}
const FShaderProgramParameter* FShaderProgram::FindParameter(const char* Name) const
{
    if (!Name || !Name[0]) return nullptr;
    for (const FShaderProgramParameter& P : Parameters) if (P.Name == Name) return &P;
    return nullptr;
}
const FShaderProgramParameter* FShaderProgram::FindParameter(ERHIShaderStage Stage, const char* Name) const
{
    if (!Name || !Name[0]) return nullptr;
    const uint8_t Mask=RHIShaderStageBit(Stage);
    for (const FShaderProgramParameter& P : Parameters)
        if (P.Name == Name && (P.StageMask == 0 || (P.StageMask & Mask))) return &P;
    return nullptr;
}
FShaderUniform* FShaderProgram::FindUniformBinding(const char* Name)
{
    if (!Name || !Name[0]) return nullptr;
    for (FNamedUniform& U : NamedUniforms)
        if (FString(Name) == FString(U.Uniform.GetDesc().Name)) return &U.Uniform;
    return nullptr;
}
FShaderUniform* FShaderProgram::FindTextureBinding(const char* Name)
{
    const FShaderProgramParameter* P=FindParameter(Name); if (!P) return nullptr;
    if (P->Kind == ERenderShaderParameterKind::Sampler)
        for (const FShaderProgramParameter& C : Parameters)
            if (C.Kind == ERenderShaderParameterKind::Texture && C.BindingSlot == P->BindingSlot)
                return FindUniformBinding(C.Name.CStr());
    return FindUniformBinding(Name);
}
bool FShaderProgram::SetUniformData(const char* Name, const void* Data, uint16_t Count)
{
    if (!Data || !Count) return false;
    const FShaderProgramParameter* P=FindParameter(Name);
    if (!P || !P->bUsed || (P->Kind != ERenderShaderParameterKind::Uniform && P->Kind != ERenderShaderParameterKind::UniformBuffer)
        || Count > (P->ArrayCount ? P->ArrayCount : 1)) return false;
    FUniformBuffer* Buffer=nullptr;
    for (FUniformBuffer& B : UniformBuffers) if (B.Binding == P->BindingSlot) { Buffer=&B; break; }
    if (!Buffer || !Buffer->Resource.IsValid()) return false;
    uint64_t Size=P->Size;
    if (P->ArrayCount > 1) Size=(Size/P->ArrayCount)*Count;
    if (!Size || static_cast<uint64_t>(P->Offset)+Size > Buffer->Size) return false;
    return Buffer->Resource->Update(P->Offset,Data,Size);
}
bool FShaderProgram::SetTextureResource(const char* Name, FTexture& Texture)
{
    const FShaderProgramParameter* P=FindParameter(Name);
    if (!P || !P->bUsed || (P->Kind != ERenderShaderParameterKind::Texture
        && P->Kind != ERenderShaderParameterKind::Sampler && P->Kind != ERenderShaderParameterKind::StorageTexture)
        || !Texture.IsValid()) return false;
    for (FResourceBinding& B : ResourceBindings)
        if (B.Binding == P->BindingSlot && (B.Type == ERHIResourceBindingType::SampledTexture
            || B.Type == ERHIResourceBindingType::Sampler || B.Type == ERHIResourceBindingType::StorageTexture))
            B.Texture=&Texture;
    return true;
}
bool FShaderProgram::SetStorageBufferResource(const char* Name, FStorageBuffer& Buffer)
{
    const FShaderProgramParameter* P=FindParameter(Name);
    if (!P || !P->bUsed || P->Kind != ERenderShaderParameterKind::StorageBuffer || !Buffer.IsValid()) return false;
    for (FResourceBinding& B : ResourceBindings)
        if (B.Binding == P->BindingSlot && B.Type == ERHIResourceBindingType::StorageBuffer) B.StorageBuffer=&Buffer;
    return true;
}
TUniquePtr<IRHIBindingSet> FShaderProgram::CreateBindingSet(IRHIDevice& Device)
{
    if (!ResourceLayout.IsValid()) return TUniquePtr<IRHIBindingSet>();
    FRHIBindingSetDesc D; D.Layout=ResourceLayout.Get(); D.DebugName="ShaderProgramBindings";
    for (const FUniformBuffer& B : UniformBuffers)
    {
        FRHIBindingResource R; R.Binding=B.Binding; R.Buffer=B.Resource.Get(); R.BufferSize=B.Size; D.Resources.Add(R);
    }
    for (const FResourceBinding& B : ResourceBindings)
    {
        if (B.Type == ERHIResourceBindingType::ConstantBuffer) continue;
        FRHIBindingResource R; R.Binding=B.Binding;
        if (B.Type == ERHIResourceBindingType::SampledTexture || B.Type == ERHIResourceBindingType::StorageTexture)
        {
            if (!B.Texture || !B.Texture->GetRHITextureView()) return TUniquePtr<IRHIBindingSet>();
            R.Texture=B.Texture->GetRHITextureView();
        }
        else if (B.Type == ERHIResourceBindingType::Sampler)
        {
            if (!B.Texture || !B.Texture->GetRHISampler()) return TUniquePtr<IRHIBindingSet>();
            R.Sampler=B.Texture->GetRHISampler();
        }
        else if (B.Type == ERHIResourceBindingType::StorageBuffer)
        {
            if (!B.StorageBuffer || !B.StorageBuffer->Resource.IsValid()) return TUniquePtr<IRHIBindingSet>();
            R.Buffer=B.StorageBuffer->Resource.Get(); R.BufferSize=B.StorageBuffer->Desc.Size;
        }
        D.Resources.Add(R);
    }
    return Device.CreateBindingSet(D);
}
bool FShaderProgram::SetUniform(FRenderPass&, const char* N, const void* D, uint16_t C)
{
    return !bCompute && SetUniformData(N,D,C);
}
bool FShaderProgram::BindTexture(FRenderPass& P, const char* N, FTexture& T)
{
    return !bCompute && SetTextureResource(N,T) && P.RefreshProgramBindings(*this);
}
bool FShaderProgram::SetUniform(FComputePass&, const char* N, const void* D, uint16_t C)
{
    return bCompute && SetUniformData(N,D,C);
}
bool FShaderProgram::BindTexture(FComputePass& P, const char* N, FTexture& T)
{
    return bCompute && SetTextureResource(N,T) && P.RefreshProgramBindings(*this);
}
bool FShaderProgram::BindStorageBuffer(FComputePass& P, const char* N, FStorageBuffer& B)
{
    return bCompute && SetStorageBufferResource(N,B) && P.RefreshProgramBindings(*this);
}

FComputePass::~FComputePass() { Destroy(); }
bool FComputePass::Create(IRHIDevice& D, const char*)
{
    Destroy(); if (!D.IsInitialized()) return false;
    Device=&D; Queue=D.GetCommandQueue(ERHICommandQueueType::Compute);
    if (!Queue) Queue=D.GetCommandQueue(ERHICommandQueueType::Graphics);
    Allocator=D.CreateCommandAllocator(ERHICommandQueueType::Compute);
    if (!Allocator.IsValid()) return false;
    CommandList=D.CreateCommandList(ERHICommandQueueType::Compute,*Allocator);
    Fence=D.CreateFence();
    if (!CommandList.IsValid() || !Fence.IsValid()) { Destroy(); return false; }
    return Queue != nullptr;
}
void FComputePass::Destroy()
{
    BindingSet.Reset(); Pipeline.Reset(); CommandList.Reset(); Allocator.Reset(); Fence.Reset();
    Device=nullptr; Queue=nullptr; Program=nullptr; FenceValue=0;
}
bool FComputePass::IsValid() const { return Device && Queue && Allocator.IsValid() && CommandList.IsValid() && Fence.IsValid(); }
bool FComputePass::Begin()
{
    if (!IsValid()) return false;
    if (FenceValue && !RHIIsSuccess(Fence->Wait(FenceValue,UINT64_MAX))) return false;
    if (!Allocator->Reset()) return false;
    Program=nullptr; Pipeline.Reset(); BindingSet.Reset();
    return CommandList->Begin();
}
bool FComputePass::BindProgram(FShaderProgram& P)
{
    if (!IsValid() || !P.IsCompute() || !P.IsValid()) return false;
    FRHIComputePipelineDesc D; D.ComputeShader=P.ComputeShader.Get(); D.ResourceLayout=P.ResourceLayout.Get();
    D.DebugName="RenderCoreComputePipeline";
    Pipeline=Device->CreateComputePipeline(D);
    if (!Pipeline.IsValid() || !CommandList->SetComputePipeline(*Pipeline)) return false;
    Program=&P; return RefreshProgramBindings(P);
}
bool FComputePass::RefreshProgramBindings(FShaderProgram& P)
{
    if (!IsValid() || Program != &P) return false;
    BindingSet=P.CreateBindingSet(*Device);
    return BindingSet.IsValid() && CommandList->SetBindingSet(0,*BindingSet);
}
bool FComputePass::BindStorageBuffer(uint8_t Binding,FStorageBuffer& Buffer,ERHIAccess)
{
    if (!Program || !Buffer.IsValid()) return false;
    for (const FShaderProgramParameter& P : Program->Parameters)
        if (P.Kind == ERenderShaderParameterKind::StorageBuffer && P.BindingSlot == Binding)
            return Program->SetStorageBufferResource(P.Name.CStr(),Buffer) && RefreshProgramBindings(*Program);
    return false;
}
bool FComputePass::BindStorageTexture(uint8_t Binding,FTexture& Texture,ERHIAccess)
{
    if (!Program || !Texture.IsValid()) return false;
    for (const FShaderProgramParameter& P : Program->Parameters)
        if (P.Kind == ERenderShaderParameterKind::StorageTexture && P.BindingSlot == Binding)
            return Program->SetTextureResource(P.Name.CStr(),Texture) && RefreshProgramBindings(*Program);
    return false;
}
bool FComputePass::SetUniform(FShaderUniform& U,const void* D,uint16_t C)
{
    return Program && U.IsValid() && Program->SetUniform(*this,U.GetDesc().Name,D,C);
}
bool FComputePass::BindTexture(uint8_t,FShaderUniform& U,FTexture& T)
{
    return Program && U.IsValid() && Program->BindTexture(*this,U.GetDesc().Name,T);
}
bool FComputePass::Dispatch(uint32_t X,uint32_t Y,uint32_t Z)
{
    return IsValid() && Program && Pipeline.IsValid() && CommandList->Dispatch(X,Y,Z);
}
void FComputePass::End()
{
    if (!IsValid() || !CommandList->End()) return;
    FRHIQueueSubmitDesc D; D.CommandLists.Add(CommandList.Get());
    FRHIQueueFencePoint S; S.Fence=Fence.Get(); S.Value=FenceValue + 1; D.Signals.Add(S);
    if (RHIIsSuccess(Queue->Submit(D)))
        FenceValue = S.Value;
}
