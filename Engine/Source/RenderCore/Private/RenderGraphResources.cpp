#include "RenderCore/RenderGraphResources.h"

#include "Core.h"
#include "RenderCore/GPUResources.h"

namespace
{
    bool IsDepthFormat(EPixelFormat Format)
    {
        return Format == EPixelFormat::D24S8 || Format == EPixelFormat::D32Float;
    }

    bool AreTextureDescsEqual(const FTextureDesc& A, const FTextureDesc& B)
    {
        return A.Width == B.Width && A.Height == B.Height
            && A.Depth == B.Depth && A.NumMips == B.NumMips
            && A.Format == B.Format && A.bRenderTarget == B.bRenderTarget
            && A.bStorage == B.bStorage && A.bSampleable == B.bSampleable;
    }

    bool IsReadAccess(ERDGResourceAccess Access)
    {
        return Access == ERDGResourceAccess::Read || Access == ERDGResourceAccess::ReadWrite;
    }

    bool IsWriteAccess(ERDGResourceAccess Access)
    {
        return Access == ERDGResourceAccess::Write || Access == ERDGResourceAccess::ReadWrite;
    }

    bool IsKnownResourceState(ERHIResourceState State)
    {
        return static_cast<uint8_t>(State)
            <= static_cast<uint8_t>(ERHIResourceState::HostWrite);
    }

    bool IsValidResourceState(ERHIResourceState State)
    {
        return State != ERHIResourceState::Undefined && IsKnownResourceState(State);
    }

    bool IsValidTextureAccess(const FTextureDesc& Desc, const FRDGTextureAccess& Access)
    {
        const bool bDepth = IsDepthFormat(Desc.Format);

        if (Desc.bRenderTarget)
        {
            // Attachment writes are transitioned by FRenderTargetResource itself.
            // A read-only attachment must be in its sampleable final state.
            if (Access.Access == ERDGResourceAccess::Read)
                return bDepth
                    ? (Desc.bSampleable && Access.State == ERHIResourceState::DepthRead)
                    : Access.State == ERHIResourceState::ShaderResource;
            return Access.Access == ERDGResourceAccess::Write
                || Access.Access == ERDGResourceAccess::ReadWrite;
        }

        if (bDepth)
            return Access.Access == ERDGResourceAccess::Read
                && Desc.bSampleable
                && Access.State == ERHIResourceState::DepthRead;

        switch (Access.Access)
        {
        case ERDGResourceAccess::Read:
            return Access.State == ERHIResourceState::ShaderResource
                || (Desc.bStorage && Access.State == ERHIResourceState::UnorderedAccess);
        case ERDGResourceAccess::Write:
        case ERDGResourceAccess::ReadWrite:
            return Desc.bStorage && Access.State == ERHIResourceState::UnorderedAccess;
        default:
            return false;
        }
    }

    ERHIResourceState GetRenderTargetFinalState(const FTextureDesc& Desc)
    {
        return IsDepthFormat(Desc.Format)
            ? (Desc.bSampleable ? ERHIResourceState::DepthRead : ERHIResourceState::DepthWrite)
            : ERHIResourceState::ShaderResource;
    }

    class FGraphPooledRenderTarget final : public IPoolRenderTarget
    {
    public:
        bool Initialize(FRenderDevice& InDevice, const FTextureDesc& InDesc)
        {
            Device = &InDevice;
            Desc = InDesc;

            if (Desc.bRenderTarget)
            {
                FRenderTargetResourceDesc TargetDesc;
                TargetDesc.Width = Desc.Width;
                TargetDesc.Height = Desc.Height;
                TargetDesc.bWindow = false;
                TargetDesc.bVSync = false;
                if (IsDepthFormat(Desc.Format))
                {
                    TargetDesc.ColorFormat = EPixelFormat::Unknown;
                    TargetDesc.DepthFormat = Desc.Format;
                    TargetDesc.bSampleableDepth = Desc.bSampleable;
                    bDepthTarget = true;
                }
                else
                {
                    TargetDesc.ColorFormat = Desc.Format;
                    TargetDesc.DepthFormat = EPixelFormat::Unknown;
                    TargetDesc.bColorStorage = Desc.bStorage;
                    bDepthTarget = false;
                }

                Target = MakeUnique<FRenderTargetResource>();
                if (!Target->Create(InDevice, TargetDesc))
                {
                    Target.Reset();
                    Device = nullptr;
                    return false;
                }
                return GetTexture() && GetTexture()->IsValid();
            }

            StandaloneTexture = MakeUnique<FTexture>();
            if (!StandaloneTexture->Create(InDevice, Desc))
            {
                StandaloneTexture.Reset();
                Device = nullptr;
                return false;
            }
            return true;
        }

        const FTextureDesc& GetDesc() const override { return Desc; }
        FTexture* GetTexture() override
        {
            if (Target.IsValid())
                return bDepthTarget ? Target->GetDepthTexture() : Target->GetColorTexture();
            return StandaloneTexture.Get();
        }
        const FTexture* GetTexture() const override
        {
            if (Target.IsValid())
                return bDepthTarget ? Target->GetDepthTexture() : Target->GetColorTexture();
            return StandaloneTexture.Get();
        }
        FRenderTargetResource* GetRenderTargetResource() override { return Target.Get(); }
        ERHIResourceState GetCurrentState() const override { return CurrentState; }
        void SetCurrentState(ERHIResourceState State) override { CurrentState = State; }

        bool IsCompatible(FRenderDevice& InDevice, const FTextureDesc& InDesc) const
        {
            return Device == &InDevice && AreTextureDescsEqual(Desc, InDesc)
                && GetTexture() && GetTexture()->IsValid();
        }

    private:
        FTextureDesc Desc;
        FRenderDevice* Device = nullptr;
        TUniquePtr<FTexture> StandaloneTexture;
        TUniquePtr<FRenderTargetResource> Target;
        bool bDepthTarget = false;
        ERHIResourceState CurrentState = ERHIResourceState::Undefined;
    };
}

struct FRDGPass
{
    FRDGPassDesc Desc;
};

FRDGResource::~FRDGResource() = default;
IPoolRenderTarget::~IPoolRenderTarget() = default;

FTexture* FRDGTexture::GetTexture()
{
    if (bExternal)
        return ExternalTexture;
    return PooledTarget.IsValid() ? PooledTarget->GetTexture() : nullptr;
}

const FTexture* FRDGTexture::GetTexture() const
{
    if (bExternal)
        return ExternalTexture;
    return PooledTarget.IsValid() ? PooledTarget->GetTexture() : nullptr;
}

FRenderTargetResource* FRDGTexture::GetRenderTargetResource() const
{
    if (bExternal)
        return ExternalTarget;
    return PooledTarget.IsValid() ? PooledTarget->GetRenderTargetResource() : nullptr;
}

FRDGPassContext::FRDGPassContext(
    FRenderDevice& InDevice,
    const FString& InPassName,
    const TArray<FRDGTextureAccess>& InTextures,
    bool bInComputePass,
    FComputePass* InAvailableComputePass,
    const TArray<FComputePass*>& InComputeDependencies,
    const TArray<FRenderPass*>& InGraphicsDependencies,
    const TArray<FComputePass*>& InPreviousFrameComputeDependencies,
    uint64_t InPreviousGraphicsRetirementValue)
    : Device(InDevice),
      PassName(InPassName),
      Textures(InTextures),
      bComputePass(bInComputePass),
      AvailableComputePass(InAvailableComputePass),
      ComputeDependencies(InComputeDependencies),
      GraphicsDependencies(InGraphicsDependencies),
      PreviousFrameComputeDependencies(InPreviousFrameComputeDependencies),
      PreviousGraphicsRetirementValue(InPreviousGraphicsRetirementValue)
{
}

const FRDGTextureAccess* FRDGPassContext::FindAccess(FRDGTextureRef Texture) const
{
    if (!Texture)
        return nullptr;
    for (const FRDGTextureAccess& Access : Textures)
        if (Access.Texture == Texture)
            return &Access;
    return nullptr;
}

FTexture* FRDGPassContext::GetTexture(FRDGTextureRef Texture) const
{
    if (!FindAccess(Texture))
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore/RDG] Pass '{}' attempted to access an undeclared texture.",
            PassName.CStr());
        return nullptr;
    }
    return Texture->GetTexture();
}

FRenderTargetResource* FRDGPassContext::GetRenderTargetResource(FRDGTextureRef Texture) const
{
    if (!FindAccess(Texture))
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore/RDG] Pass '{}' attempted to access an undeclared render target.",
            PassName.CStr());
        return nullptr;
    }
    return Texture->GetRenderTargetResource();
}

bool FRDGPassContext::Prepare(FRenderPass& Pass) const
{
    if (Pass.GetRenderDevice() != &Device)
        return false;

    // Graphics texture accesses are tied to one declared output target. The
    // context cannot safely prepare arbitrary render passes outside that target.
    FRenderTargetResource* OutputTarget = nullptr;
    for (const FRDGTextureAccess& Access : Textures)
    {
        if (!IsWriteAccess(Access.Access) || !Access.Texture->Desc.bRenderTarget)
            continue;
        FRenderTargetResource* Candidate = Access.Texture->GetRenderTargetResource();
        if (!Candidate || (OutputTarget && OutputTarget != Candidate))
            return false;
        OutputTarget = Candidate;
    }
    if (!OutputTarget || OutputTarget->GetPrimaryPass() != &Pass
        || (PreparedRenderPass && PreparedRenderPass != &Pass))
        return false;

    // Build the complete transition batch first. FRenderPass appends it only
    // after validating every resource and duplicate transition.
    TArray<FRHIResourceBarrierDesc> Barriers;
    for (const FRDGTextureAccess& Access : Textures)
    {
        FRDGTexture* Texture = Access.Texture;
        if (Texture->Desc.bRenderTarget && IsWriteAccess(Access.Access)
            && !IsDepthFormat(Texture->Desc.Format))
        {
            if (!Texture->GetRenderTargetResource())
                return false;
            continue;
        }

        FTexture* Resource = Texture ? Texture->GetTexture() : nullptr;
        if (!Resource || !Resource->IsValid())
            return false;

        if (IsDepthFormat(Texture->Desc.Format) && IsReadAccess(Access.Access)
            && !Texture->Desc.bSampleable)
            return false;

        if (Texture->Desc.bRenderTarget && Access.Access == ERDGResourceAccess::Read
            && Access.State != GetRenderTargetFinalState(Texture->Desc))
            return false;

        const ERHIResourceState Before = Texture->GetCurrentState();
        if (Before == Access.State)
            continue;

        IRHITextureView* View = Resource->GetRHITextureView();
        if (!View)
            return false;

        FRHIResourceBarrierDesc& Barrier = Barriers.Emplace();
        Barrier.Resource = View;
        Barrier.Before = Before;
        Barrier.After = Access.State;
    }

    if (!Pass.PrepareResourceBarriers(Barriers))
        return false;
    PreparedRenderPass = &Pass;
    bPrepared = true;
    return true;
}

void FRDGPassContext::DiscardPreparedResourceBarriers()
{
    if (PreparedRenderPass && !bBeganRenderPass)
        PreparedRenderPass->DiscardPreparedResourceBarriers();
    PreparedRenderPass = nullptr;
}

FRenderPass* FRDGPassContext::BeginRenderPass(FRDGTextureRef Output, bool bClear)
{
    if (!Output)
        return nullptr;
    FRenderTargetResource* Target = Output->GetRenderTargetResource();
    return Target ? BeginRenderPass(Output, Target->GetRect(), bClear) : nullptr;
}

FRenderPass* FRDGPassContext::BeginRenderPass(
    FRDGTextureRef Output, const FIntRect& Viewport, bool bClear)
{
    const FRDGTextureAccess* DeclaredAccess = FindAccess(Output);
    if (bComputePass || ActiveRenderPass || ActiveComputePass
        || !Output || !Output->Desc.bRenderTarget || Viewport.IsEmpty()
        || !DeclaredAccess || !IsWriteAccess(DeclaredAccess->Access))
        return nullptr;

    FRenderTargetResource* Target = Output->GetRenderTargetResource();
    if (!Target || Target->GetRenderDevice() != &Device
        || (!bClear && !Target->HasInitializedAttachmentContents()))
        return nullptr;
    for (const FRDGTextureAccess& Access : Textures)
    {
        if (!IsWriteAccess(Access.Access) || !Access.Texture->Desc.bRenderTarget)
            continue;
        if (Access.Texture->GetRenderTargetResource() != Target)
            return nullptr;
        if (!bClear && Access.Access != ERDGResourceAccess::ReadWrite)
            return nullptr;
    }

    FRenderPass* Pass = Target->GetPrimaryPass();
    if (!Pass)
        return nullptr;

    bool bGraphManagesOutputDepth = false;
    for (const FRDGTextureAccess& Access : Textures)
    {
        // Suppress the target's implicit depth transitions whenever the graph
        // declares its depth attachment, whether this pass reads or writes it.
        if (Access.Texture && IsDepthFormat(Access.Texture->Desc.Format)
            && Access.Texture->GetRenderTargetResource() == Target)
        {
            bGraphManagesOutputDepth = true;
            break;
        }
    }

    ActiveOutput = Output;
    if (!Prepare(*Pass))
    {
        ActiveOutput = nullptr;
        return nullptr;
    }
    if (!Pass->Begin(*Target, Viewport, bClear, bGraphManagesOutputDepth))
    {
        Pass->DiscardPreparedResourceBarriers();
        ActiveOutput = nullptr;
        return nullptr;
    }

    for (FComputePass* Dependency : ComputeDependencies)
    {
        if (Dependency && !Pass->WaitForComputePass(*Dependency))
        {
            Pass->Abort();
            ActiveOutput = nullptr;
            return nullptr;
        }
    }
    for (FComputePass* Dependency : PreviousFrameComputeDependencies)
    {
        if (Dependency && !Pass->WaitForComputePass(*Dependency))
        {
            Pass->Abort();
            ActiveOutput = nullptr;
            return nullptr;
        }
    }
    ActiveRenderPass = Pass;
    bBeganRenderPass = true;
    bEndedRenderPass = false;
    bRenderPassSucceeded = true;
    return Pass;
}

bool FRDGPassContext::EndRenderPass(bool bPresentWindowFrame)
{
    if (!ActiveRenderPass || !bBeganRenderPass || bEndedRenderPass)
        return false;

    bRenderPassSucceeded = ActiveRenderPass->End(bPresentWindowFrame);
    ActiveRenderPass = nullptr;
    bEndedRenderPass = true;
    bPreviousComputeDependenciesQueued =
        bRenderPassSucceeded && !PreviousFrameComputeDependencies.IsEmpty();
    return bRenderPassSucceeded;
}

bool FRDGPassContext::AbortRenderPass()
{
    if (!ActiveRenderPass || !bBeganRenderPass || bEndedRenderPass)
        return false;

    const bool bAborted = ActiveRenderPass->Abort();
    ActiveRenderPass = nullptr;
    bEndedRenderPass = true;
    bRenderPassSucceeded = false;
    return bAborted;
}

bool FRDGPassContext::Prepare(FComputePass& Pass) const
{
    if (!bComputePass || !Pass.IsRecording())
        return false;

    TArray<FRHIResourceBarrierDesc> Barriers;
    for (const FRDGTextureAccess& Access : Textures)
    {
        FRDGTexture* Texture = Access.Texture;
        if (!Texture || (Texture->Desc.bRenderTarget && IsWriteAccess(Access.Access)))
            return false;

        FTexture* Resource = Texture->GetTexture();
        if (!Resource || !Resource->IsValid())
            return false;

        const ERHIResourceState Before = Texture->GetCurrentState();
        if (Before == Access.State)
            continue;

        IRHITextureView* View = Resource->GetRHITextureView();
        if (!View)
            return false;

        FRHIResourceBarrierDesc& Barrier = Barriers.Emplace();
        Barrier.Resource = View;
        Barrier.Before = Before;
        Barrier.After = Access.State;
    }

    if (!Pass.PrepareResourceBarriers(Barriers))
        return false;
    bPrepared = true;
    return true;
}

FComputePass* FRDGPassContext::BeginComputePass()
{
    if (!bComputePass || !AvailableComputePass || ActiveComputePass
        || ActiveRenderPass || !AvailableComputePass->Begin())
        return nullptr;

    ActiveComputePass = AvailableComputePass;
    bBeganComputePass = true;
    bEndedComputePass = false;
    bComputePassSucceeded = true;

    for (FRenderPass* Dependency : GraphicsDependencies)
    {
        if (Dependency && !ActiveComputePass->WaitForRenderPass(*Dependency))
        {
            ActiveComputePass->Abort();
            ActiveComputePass = nullptr;
            return nullptr;
        }
    }
    if (PreviousGraphicsRetirementValue
        && !ActiveComputePass->WaitForGraphicsRetirement(PreviousGraphicsRetirementValue))
    {
        ActiveComputePass->Abort();
        ActiveComputePass = nullptr;
        return nullptr;
    }
    if (!Prepare(*ActiveComputePass))
    {
        ActiveComputePass->Abort();
        ActiveComputePass = nullptr;
        return nullptr;
    }
    return ActiveComputePass;
}

bool FRDGPassContext::EndComputePass()
{
    if (!ActiveComputePass || !bBeganComputePass || bEndedComputePass)
        return false;

    bComputePassSucceeded = ActiveComputePass->End();
    ActiveComputePass = nullptr;
    bEndedComputePass = true;
    return bComputePassSucceeded;
}

FRDGBuilder::FRDGBuilder() = default;

FRDGBuilder::~FRDGBuilder()
{
    ReleaseAll();
    ClearPool();
}

FRDGTextureRef FRDGBuilder::CreateTexture(const FTextureDesc& Desc)
{
    if (bExecuting || !Desc.IsValid())
        return nullptr;

    TUniquePtr<FRDGTexture> Texture(new FRDGTexture(Desc));
    Texture->Owner = this;
    Texture->GraphIndex = Textures.Num();
    Textures.Add(eastl::move(Texture));
    return Textures[Textures.Num() - 1].Get();
}

FRDGTextureRef FRDGBuilder::RegisterExternalTexture(
    FTexture& Texture,
    ERHIResourceState InitialState,
    FRenderTargetResource* Target,
    uint32_t ColorAttachmentIndex)
{
    if (bExecuting || !Texture.IsValid()
        || (!Target && (!IsKnownResourceState(InitialState) || ColorAttachmentIndex != 0)))
        return nullptr;
    if (Target && (!Target->IsValid()
        || Target->GetColorTexture(ColorAttachmentIndex) != &Texture
        || Target->GetRenderDevice() == nullptr))
        return nullptr;

    // One native texture must never have multiple graph handles: that would
    // split dependency/state tracking and hide aliases from the graph compiler.
    for (const TUniquePtr<FRDGTexture>& Existing : Textures)
    {
        if (!Existing->bExternal || Existing->ExternalTexture != &Texture)
            continue;
        return Existing->ExternalTarget == Target
            && Existing->ExternalColorAttachmentIndex == ColorAttachmentIndex
            ? Existing.Get() : nullptr;
    }

    TUniquePtr<FRDGTexture> GraphTexture(new FRDGTexture(Texture.GetDesc()));
    GraphTexture->Owner = this;
    GraphTexture->GraphIndex = Textures.Num();
    GraphTexture->ExternalTexture = &Texture;
    GraphTexture->ExternalTarget = Target;
    GraphTexture->ExternalColorAttachmentIndex = ColorAttachmentIndex;
    GraphTexture->bExternal = true;
    GraphTexture->CurrentState = Target
        ? Target->GetColorResourceState(ColorAttachmentIndex) : InitialState;

    Textures.Add(eastl::move(GraphTexture));
    return Textures[Textures.Num() - 1].Get();
}

FRDGTextureRef FRDGBuilder::RegisterExternalRenderTarget(
    FRenderTargetResource& Target,
    uint32_t ColorAttachmentIndex)
{
    if (bExecuting || !Target.IsValid() || !Target.GetRenderDevice())
        return nullptr;

    if (FTexture* Texture = Target.GetColorTexture(ColorAttachmentIndex))
        return RegisterExternalTexture(
            *Texture, Target.GetColorResourceState(ColorAttachmentIndex),
            &Target, ColorAttachmentIndex);

    FTextureDesc Desc;
    if (!Target.GetColorAttachmentDesc(ColorAttachmentIndex, Desc)
        || !Desc.bRenderTarget)
        return nullptr;

    for (const TUniquePtr<FRDGTexture>& Existing : Textures)
    {
        if (Existing->bExternal && Existing->ExternalTarget == &Target
            && !Existing->bExternalDepthAttachment
            && Existing->ExternalColorAttachmentIndex == ColorAttachmentIndex)
            return Existing.Get();
    }

    TUniquePtr<FRDGTexture> GraphTexture(new FRDGTexture(Desc));
    GraphTexture->Owner = this;
    GraphTexture->GraphIndex = Textures.Num();
    GraphTexture->ExternalTarget = &Target;
    GraphTexture->ExternalColorAttachmentIndex = ColorAttachmentIndex;
    GraphTexture->bExternal = true;
    GraphTexture->CurrentState = Target.GetColorResourceState(ColorAttachmentIndex);
    Textures.Add(eastl::move(GraphTexture));
    return Textures[Textures.Num() - 1].Get();
}

FRDGTextureRef FRDGBuilder::RegisterExternalDepthTexture(FRenderTargetResource& Target)
{
    if (bExecuting || !Target.IsValid() || !Target.GetRenderDevice())
        return nullptr;

    FTexture* DepthTexture = Target.GetDepthTexture();
    if (!DepthTexture || !DepthTexture->IsValid())
        return nullptr;

    for (const TUniquePtr<FRDGTexture>& Existing : Textures)
    {
        if (Existing->bExternal && Existing->ExternalTarget == &Target
            && Existing->bExternalDepthAttachment)
            return Existing->ExternalTexture == DepthTexture ? Existing.Get() : nullptr;
    }

    TUniquePtr<FRDGTexture> GraphTexture(new FRDGTexture(DepthTexture->GetDesc()));
    GraphTexture->Owner = this;
    GraphTexture->GraphIndex = Textures.Num();
    GraphTexture->ExternalTexture = DepthTexture;
    GraphTexture->ExternalTarget = &Target;
    GraphTexture->bExternalDepthAttachment = true;
    GraphTexture->bExternal = true;
    GraphTexture->CurrentState = Target.GetDepthResourceState();
    Textures.Add(eastl::move(GraphTexture));
    return Textures[Textures.Num() - 1].Get();
}


bool FRDGBuilder::AddPass(const FRDGPassDesc& Desc, uint32_t* OutPassIndex)
{
    if (bExecuting || !Desc.Execute.IsBound()
        || (Desc.Type != ERDGPassType::Graphics && Desc.Type != ERDGPassType::Compute))
        return false;

    uint32_t RenderTargetWriteCount = 0;
    bool bHasUnownedRenderTargetWrite = false;
    FRenderTargetResource* DeclaredOutputTarget = nullptr;
    for (int32_t Index = 0; Index < Desc.Textures.Num(); ++Index)
    {
        const FRDGTextureAccess& Access = Desc.Textures[Index];
        FRDGTextureRef Texture = Access.Texture;
        if (!Texture || Texture->Owner != this || Texture->GraphIndex < 0
            || Texture->GraphIndex >= Textures.Num()
            || Textures[Texture->GraphIndex].Get() != Texture
            || !IsValidResourceState(Access.State)
            || !IsValidTextureAccess(Texture->Desc, Access))
            return false;

        if (Desc.Type == ERDGPassType::Compute
            && Texture->Desc.bRenderTarget && IsWriteAccess(Access.Access))
            return false;
        if (Desc.Type == ERDGPassType::Compute && IsWriteAccess(Access.Access)
            && Access.State != ERHIResourceState::UnorderedAccess)
            return false;
        if (Desc.Type == ERDGPassType::Graphics
            && Access.State == ERHIResourceState::UnorderedAccess)
            return false;
        if (Desc.Type == ERDGPassType::Compute
            && Access.Access == ERDGResourceAccess::Read
            && Access.State != (IsDepthFormat(Texture->Desc.Format)
                ? ERHIResourceState::DepthRead
                : (Texture->Desc.bStorage
                    && Access.State == ERHIResourceState::UnorderedAccess
                    ? ERHIResourceState::UnorderedAccess
                    : ERHIResourceState::ShaderResource)))
            return false;
        if (Texture->Desc.bRenderTarget && IsWriteAccess(Access.Access))
        {
            ++RenderTargetWriteCount;
            FRenderTargetResource* Target = Texture->GetRenderTargetResource();
            if (Target)
            {
                if (bHasUnownedRenderTargetWrite
                    || (DeclaredOutputTarget && DeclaredOutputTarget != Target))
                    return false;
                DeclaredOutputTarget = Target;
            }
            else
            {
                if (DeclaredOutputTarget || RenderTargetWriteCount > 1)
                    return false;
                bHasUnownedRenderTargetWrite = true;
            }
        }
        if (RenderTargetWriteCount > 1
            && !DeclaredOutputTarget)
            return false;

        for (int32_t Previous = 0; Previous < Index; ++Previous)
            if (Desc.Textures[Previous].Texture == Texture)
                return false;
    }

    if (DeclaredOutputTarget)
    {
        // Every color attachment of a multi-target framebuffer must be
        // represented in this pass's declarations.
        for (uint32_t Attachment = 0;
            Attachment < DeclaredOutputTarget->GetNumColorAttachments(); ++Attachment)
        {
            bool bDeclared = false;
            for (const FRDGTextureAccess& Access : Desc.Textures)
            {
                if (Access.Texture
                    && !Access.Texture->bExternalDepthAttachment
                    && Access.Texture->GetRenderTargetResource() == DeclaredOutputTarget
                    && Access.Texture->ExternalColorAttachmentIndex == Attachment
                    && IsWriteAccess(Access.Access))
                {
                    bDeclared = true;
                    break;
                }
            }
            if (!bDeclared)
                return false;
        }
    }

    if (Desc.Type == ERDGPassType::Graphics
        && !Desc.Textures.IsEmpty() && RenderTargetWriteCount == 0)
        return false;

    const uint32_t PassIndex = static_cast<uint32_t>(Passes.Num());
    for (uint32_t Dependency : Desc.Dependencies)
        if (Dependency >= PassIndex)
            return false;

    TUniquePtr<FRDGPass> Pass(new FRDGPass());
    Pass->Desc = Desc;
    Passes.Add(eastl::move(Pass));
    if (OutPassIndex)
        *OutPassIndex = PassIndex;
    return true;
}

TSharedPtr<IPoolRenderTarget> FRDGBuilder::AcquirePooledTarget(
    FRenderDevice& Device,
    const FTextureDesc& Desc)
{
    // GPU allocations retain raw backend-device ownership. The graph must be
    // cleared while its original device is still alive before changing devices.
    if (PoolDevice && PoolDevice != &Device)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore/RDG] Render graph pool belongs to a different device; call ClearPool() before reusing this builder.");
        return TSharedPtr<IPoolRenderTarget>();
    }
    PoolDevice = &Device;

    for (TSharedPtr<IPoolRenderTarget>& Pooled : PooledTargets)
    {
        if (!Pooled.IsValid() || Pooled.GetSharedReferenceCount() != 1)
            continue;
        FGraphPooledRenderTarget* Candidate =
            static_cast<FGraphPooledRenderTarget*>(Pooled.Get());
        if (Candidate->IsCompatible(Device, Desc))
            return Pooled;
    }

    TSharedPtr<FGraphPooledRenderTarget> NewTarget = MakeShared<FGraphPooledRenderTarget>();
    if (!NewTarget->Initialize(Device, Desc))
        return TSharedPtr<IPoolRenderTarget>();

    TSharedPtr<IPoolRenderTarget> Result = NewTarget;
    PooledTargets.Add(Result);
    return Result;
}

bool FRDGBuilder::Execute(FRenderDevice& Device)
{
    if (bExecuting || !Device.IsInitialized())
        return false;
    if (PoolDevice && PoolDevice != &Device)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore/RDG] Render graph pool belongs to a different device; call ClearPool() while the original device is still alive.");
        return false;
    }
    if (Passes.IsEmpty())
        return true;

    if (!PoolDevice)
        PoolDevice = &Device;

    bExecuting = true;
    struct FExecutionGuard
    {
        bool& Flag;
        ~FExecutionGuard() { Flag = false; }
    } Guard{bExecuting};

    const uint32_t PassCount = static_cast<uint32_t>(Passes.Num());
    TArray<TArray<uint32_t>> Dependents;
    TArray<TArray<uint32_t>> Prerequisites;
    TArray<uint32_t> Indegree;
    Dependents.SetNum(static_cast<int32_t>(PassCount));
    Prerequisites.SetNum(static_cast<int32_t>(PassCount));
    Indegree.SetNum(static_cast<int32_t>(PassCount));

    const auto AddDependency = [&](uint32_t Before, uint32_t After)
    {
        if (Before == After)
            return;
        TArray<uint32_t>& Edges = Dependents[static_cast<int32_t>(Before)];
        for (uint32_t Existing : Edges)
            if (Existing == After)
                return;
        Edges.Add(After);
        Prerequisites[static_cast<int32_t>(After)].Add(Before);
        ++Indegree[static_cast<int32_t>(After)];
    };

    struct FResourceHistory
    {
        int32_t LastWriter = -1;
        bool bHasInitialContents = false;
        TArray<uint32_t> Readers;
    };
    TArray<FResourceHistory> Histories;
    Histories.SetNum(Textures.Num());
    for (int32_t Index = 0; Index < Textures.Num(); ++Index)
        Histories[Index].bHasInitialContents = Textures[Index]->bExternal;

    for (uint32_t PassIndex = 0; PassIndex < PassCount; ++PassIndex)
    {
        const FRDGPassDesc& Desc = Passes[static_cast<int32_t>(PassIndex)]->Desc;
        for (uint32_t Dependency : Desc.Dependencies)
            AddDependency(Dependency, PassIndex);

        for (const FRDGTextureAccess& Access : Desc.Textures)
        {
            const int32_t TextureIndex = Access.Texture->GraphIndex;
            if (TextureIndex < 0 || TextureIndex >= Textures.Num()
                || Textures[TextureIndex].Get() != Access.Texture)
                return false;

            FResourceHistory& History = Histories[TextureIndex];
            if (IsReadAccess(Access.Access))
            {
                if (History.LastWriter < 0 && !History.bHasInitialContents)
                {
                    TELOS_LOG(LogCore, Warning,
                        "[RenderCore/RDG] Pass '{}' reads a transient texture before any pass writes it.",
                        Desc.Name.CStr());
                    return false;
                }
                if (History.LastWriter >= 0)
                    AddDependency(static_cast<uint32_t>(History.LastWriter), PassIndex);
            }

            if (IsWriteAccess(Access.Access))
            {
                if (History.LastWriter >= 0)
                    AddDependency(static_cast<uint32_t>(History.LastWriter), PassIndex);
                for (uint32_t Reader : History.Readers)
                    AddDependency(Reader, PassIndex);
                History.Readers.Empty();
                History.LastWriter = static_cast<int32_t>(PassIndex);
            }
            else
            {
                History.Readers.Add(PassIndex);
            }
        }
    }

    // Stable Kahn topological sort; independent passes retain insertion order.
    TArray<uint32_t> Ready;
    for (uint32_t Index = 0; Index < PassCount; ++Index)
        if (Indegree[static_cast<int32_t>(Index)] == 0)
            Ready.Add(Index);

    TArray<uint32_t> Schedule;
    for (int32_t ReadyIndex = 0; ReadyIndex < Ready.Num(); ++ReadyIndex)
    {
        const uint32_t PassIndex = Ready[ReadyIndex];
        Schedule.Add(PassIndex);
        for (uint32_t Dependent : Dependents[static_cast<int32_t>(PassIndex)])
        {
            uint32_t& Count = Indegree[static_cast<int32_t>(Dependent)];
            if (--Count == 0)
                Ready.Add(Dependent);
        }
    }

    if (Schedule.Num() != static_cast<int32_t>(PassCount))
    {
        TELOS_LOG(LogCore, Error, "[RenderCore/RDG] Render graph contains a dependency cycle.");
        return false;
    }

    // Compute each transient resource's first/last scheduled use. A single RHI
    // allocation may back multiple logical graph handles when their intervals
    // do not overlap. The alias edge also carries cross-queue synchronization.
    struct FTextureLifetime
    {
        int32_t FirstUse = -1;
        int32_t LastUse = -1;
        uint32_t FirstPass = 0;
        uint32_t LastPass = 0;
        TArray<uint32_t> UsePasses;
    };
    TArray<FTextureLifetime> Lifetimes;
    Lifetimes.SetNum(Textures.Num());

    for (int32_t Position = 0; Position < Schedule.Num(); ++Position)
    {
        const uint32_t PassIndex = Schedule[Position];
        const FRDGPassDesc& Desc = Passes[static_cast<int32_t>(PassIndex)]->Desc;
        for (const FRDGTextureAccess& Access : Desc.Textures)
        {
            const int32_t TextureIndex = Access.Texture->GraphIndex;
            FTextureLifetime& Lifetime = Lifetimes[TextureIndex];
            if (Lifetime.FirstUse < 0)
            {
                Lifetime.FirstUse = Position;
                Lifetime.FirstPass = PassIndex;
            }
            Lifetime.LastUse = Position;
            Lifetime.LastPass = PassIndex;
            Lifetime.UsePasses.Add(PassIndex);
        }
    }

    // Drop this graph's previous frame associations before building the
    // current alias plan. The pool itself retains every backing allocation.
    for (const TUniquePtr<FRDGTexture>& Texture : Textures)
        if (!Texture->bExternal)
            Texture->PooledTarget.Reset();

    TArray<int32_t> LifetimeOrder;
    for (int32_t Index = 0; Index < Textures.Num(); ++Index)
        if (!Textures[Index]->bExternal && Lifetimes[Index].FirstUse >= 0)
            LifetimeOrder.Add(Index);

    // Stable insertion sort by first use.
    for (int32_t Index = 1; Index < LifetimeOrder.Num(); ++Index)
    {
        const int32_t Value = LifetimeOrder[Index];
        int32_t InsertAt = Index;
        while (InsertAt > 0
            && Lifetimes[Value].FirstUse
                < Lifetimes[LifetimeOrder[InsertAt - 1]].FirstUse)
        {
            LifetimeOrder[InsertAt] = LifetimeOrder[InsertAt - 1];
            --InsertAt;
        }
        LifetimeOrder[InsertAt] = Value;
    }

    struct FAliasSlot
    {
        TSharedPtr<IPoolRenderTarget> Target;
        FTextureDesc Desc;
        int32_t LastUse = -1;
        uint32_t LastPass = 0;
        TArray<uint32_t> UsePasses;
    };
    TArray<FAliasSlot> AliasSlots;

    for (int32_t TextureIndex : LifetimeOrder)
    {
        FRDGTexture& Texture = *Textures[TextureIndex];
        const FTextureLifetime& Lifetime = Lifetimes[TextureIndex];
        FAliasSlot* ChosenSlot = nullptr;
        for (FAliasSlot& Slot : AliasSlots)
        {
            if (Slot.LastUse < Lifetime.FirstUse
                && AreTextureDescsEqual(Slot.Desc, Texture.Desc))
            {
                ChosenSlot = &Slot;
                break;
            }
        }

        if (ChosenSlot)
        {
            // Multiple read-only users may execute concurrently on different
            // queues. Wait for every pass that used the previous logical image,
            // not merely the final pass in the linearized topological schedule.
            for (uint32_t PreviousUse : ChosenSlot->UsePasses)
                AddDependency(PreviousUse, Lifetime.FirstPass);
            Texture.PooledTarget = ChosenSlot->Target;
            ChosenSlot->LastUse = Lifetime.LastUse;
            ChosenSlot->LastPass = Lifetime.LastPass;
            ChosenSlot->UsePasses = Lifetime.UsePasses;
        }
        else
        {
            TSharedPtr<IPoolRenderTarget> Allocation =
                AcquirePooledTarget(Device, Texture.Desc);
            if (!Allocation.IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore/RDG] Failed to allocate transient texture for alias plan.");
                return false;
            }
            FAliasSlot& Slot = AliasSlots.Emplace();
            Slot.Target = Allocation;
            Slot.Desc = Texture.Desc;
            Slot.LastUse = Lifetime.LastUse;
            Slot.LastPass = Lifetime.LastPass;
            Slot.UsePasses = Lifetime.UsePasses;
            Texture.PooledTarget = Allocation;
        }
    }

    // Validate imports and realize all resources that participate in the graph.
    for (int32_t Index = 0; Index < Textures.Num(); ++Index)
    {
        FRDGTexture& Texture = *Textures[Index];
        if (Texture.bExternal)
        {
            bool bExternalIsValid = false;
            if (!Texture.ExternalTarget)
            {
                bExternalIsValid = Texture.ExternalTexture
                    && Texture.ExternalTexture->IsValid()
                    && AreTextureDescsEqual(Texture.Desc, Texture.ExternalTexture->GetDesc());
            }
            else if (Texture.ExternalTarget->IsValid()
                && Texture.ExternalTarget->GetRenderDevice() == &Device)
            {
                if (Texture.bExternalDepthAttachment)
                {
                    bExternalIsValid = Texture.ExternalTexture
                        && Texture.ExternalTexture->IsValid()
                        && Texture.ExternalTarget->GetDepthTexture() == Texture.ExternalTexture
                        && AreTextureDescsEqual(Texture.Desc, Texture.ExternalTexture->GetDesc());
                }
                else if (Texture.ExternalTexture)
                {
                    bExternalIsValid = Texture.ExternalTexture->IsValid()
                        && Texture.ExternalTarget->GetColorTexture(
                            Texture.ExternalColorAttachmentIndex) == Texture.ExternalTexture
                        && AreTextureDescsEqual(Texture.Desc, Texture.ExternalTexture->GetDesc());
                }
                else
                {
                    // Window swapchain outputs are target-backed graph handles;
                    // their current image is acquired by the target at BeginFrame.
                    FTextureDesc CurrentDesc;
                    bExternalIsValid = Texture.ExternalTarget->GetColorAttachmentDesc(
                        Texture.ExternalColorAttachmentIndex, CurrentDesc)
                        && AreTextureDescsEqual(Texture.Desc, CurrentDesc);
                }
            }

            if (!bExternalIsValid)
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore/RDG] An external texture or target-backed attachment became invalid or changed before graph execution.");
                return false;
            }

            if (Texture.ExternalTarget)
            {
                Texture.CurrentState = Texture.bExternalDepthAttachment
                    ? Texture.ExternalTarget->GetDepthResourceState()
                    : Texture.ExternalTarget->GetColorResourceState(
                        Texture.ExternalColorAttachmentIndex);
            }
            continue;
        }

        // Unused transient declarations do not need a GPU allocation.
        if (Lifetimes[Index].FirstUse < 0)
            continue;
        if (!Texture.PooledTarget.IsValid()
            || !Texture.GetTexture() || !Texture.GetTexture()->IsValid())
        {
            TELOS_LOG(LogCore, Warning, "[RenderCore/RDG] Failed to realize transient texture.");
            return false;
        }
        Texture.CurrentState = Texture.PooledTarget->GetCurrentState();
    }

    // Allocate three reusable compute command/fence slots for every compute
    // pass ordinal. Reusing a slot waits only for that slot's previous submission.
    uint32_t ComputePassCount = 0;
    for (uint32_t PassIndex : Schedule)
        if (Passes[static_cast<int32_t>(PassIndex)]->Desc.Type == ERDGPassType::Compute)
            ++ComputePassCount;

    constexpr uint32_t ComputeFramesInFlight = 3;
    const uint32_t RequiredComputePassSlots = ComputePassCount * ComputeFramesInFlight;
    while (static_cast<uint32_t>(ComputePassPool.Num()) < RequiredComputePassSlots)
        ComputePassPool.Add(TUniquePtr<FComputePass>(new FComputePass()));

    for (uint32_t Index = 0; Index < RequiredComputePassSlots; ++Index)
    {
        FComputePass* ComputePass = ComputePassPool[static_cast<int32_t>(Index)].Get();
        if (!ComputePass->IsValid() && !ComputePass->Create(Device, "RenderGraphComputePass"))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderCore/RDG] Failed to create compute command slot {}.", Index);
            return false;
        }
    }

    const uint32_t ActiveComputeFrame = ComputePassCount
        ? ComputeFrameIndex : 0;
    if (ComputePassCount)
        ComputeFrameIndex = (ComputeFrameIndex + 1) % ComputeFramesInFlight;

    const uint64_t PreviousGraphicsRetirementValue =
        Device.GetCommittedGraphicsRetirementValue();
    const TArray<FComputePass*> PreviousComputePasses = PreviousExecutionComputePasses;

    TArray<FComputePass*> ExecutedComputePasses;
    ExecutedComputePasses.SetNum(static_cast<int32_t>(PassCount));
    TArray<FRenderPass*> ExecutedGraphicsPasses;
    ExecutedGraphicsPasses.SetNum(static_cast<int32_t>(PassCount));
    TArray<FComputePass*> CurrentExecutionComputePasses;

    bool bPreviousComputeWaitConsumed = false;
    bool bPreviousGraphicsWaitSubmitted = false;
    uint32_t ComputePassOrdinal = 0;

    const auto UpdatePassResourceStates = [&](const FRDGPassDesc& Desc)
    {
        for (const FRDGTextureAccess& Access : Desc.Textures)
        {
            FRDGTexture* Texture = Access.Texture;
            if (IsDepthFormat(Texture->Desc.Format))
            {
                if (Texture->bExternalDepthAttachment && Texture->ExternalTarget)
                    Texture->ExternalTarget->SetDepthResourceState(Access.State);
                else
                    Texture->CurrentState = Access.State;
            }
            else if (!Texture->Desc.bRenderTarget)
                Texture->CurrentState = Access.State;
            else if (IsWriteAccess(Access.Access))
                Texture->CurrentState = GetRenderTargetFinalState(Texture->Desc);
            if (Texture->PooledTarget.IsValid())
                Texture->PooledTarget->SetCurrentState(Texture->CurrentState);
        }
    };

    const auto StoreCurrentComputePasses = [&]()
    {
        if (!CurrentExecutionComputePasses.IsEmpty())
            PreviousExecutionComputePasses = CurrentExecutionComputePasses;
        else if (bPreviousComputeWaitConsumed)
            PreviousExecutionComputePasses.Empty();
    };

    for (uint32_t PassIndex : Schedule)
    {
        FRDGPassDesc& Desc = Passes[static_cast<int32_t>(PassIndex)]->Desc;
        FRenderTargetResource* DeclaredOutputTarget = nullptr;
        FRDGTextureRef RenderTargetOutput = nullptr;
        for (const FRDGTextureAccess& Access : Desc.Textures)
        {
            if (IsWriteAccess(Access.Access) && Access.Texture->Desc.bRenderTarget)
            {
                FRenderTargetResource* Target = Access.Texture->GetRenderTargetResource();
                if (!Target || (DeclaredOutputTarget && DeclaredOutputTarget != Target))
                    return false;
                DeclaredOutputTarget = Target;
                if (!RenderTargetOutput)
                    RenderTargetOutput = Access.Texture;
            }
        }

        TArray<FComputePass*> ComputeDependencies;
        TArray<FRenderPass*> GraphicsDependencies;
        for (uint32_t Dependency : Prerequisites[static_cast<int32_t>(PassIndex)])
        {
            if (ExecutedComputePasses[static_cast<int32_t>(Dependency)])
                ComputeDependencies.Add(ExecutedComputePasses[static_cast<int32_t>(Dependency)]);
            if (ExecutedGraphicsPasses[static_cast<int32_t>(Dependency)])
                GraphicsDependencies.Add(ExecutedGraphicsPasses[static_cast<int32_t>(Dependency)]);
        }

        const bool bComputePass = Desc.Type == ERDGPassType::Compute;
        FComputePass* AvailableComputePass = nullptr;
        if (bComputePass)
        {
            const uint32_t SlotIndex =
                ComputePassOrdinal * ComputeFramesInFlight + ActiveComputeFrame;
            AvailableComputePass = ComputePassPool[static_cast<int32_t>(SlotIndex)].Get();
            ++ComputePassOrdinal;
        }

        TArray<FComputePass*> PreviousFrameComputeDependencies;
        if (!bComputePass && !bPreviousComputeWaitConsumed)
            PreviousFrameComputeDependencies = PreviousComputePasses;
        const uint64_t PreviousGraphicsWait =
            bComputePass && !bPreviousGraphicsWaitSubmitted
            ? PreviousGraphicsRetirementValue : 0;

        FRDGPassContext Context(
            Device,
            Desc.Name,
            Desc.Textures,
            bComputePass,
            AvailableComputePass,
            ComputeDependencies,
            GraphicsDependencies,
            PreviousFrameComputeDependencies,
            PreviousGraphicsWait);

        const bool bPassSucceeded = Desc.Execute.Execute(Context);
        const bool bResourcesPrepared = Desc.Textures.IsEmpty() || Context.bPrepared;
        bool bPassCompleted = false;

        if (bComputePass)
        {
            bPassCompleted = Context.bBeganComputePass && Context.bEndedComputePass
                && Context.bComputePassSucceeded && !Context.ActiveComputePass;
            if (Context.bEndedComputePass && Context.bComputePassSucceeded)
            {
                if (PreviousGraphicsWait != 0)
                    bPreviousGraphicsWaitSubmitted = true;
                ExecutedComputePasses[static_cast<int32_t>(PassIndex)] = AvailableComputePass;
                bool bAlreadyTracked = false;
                for (FComputePass* Existing : CurrentExecutionComputePasses)
                    if (Existing == AvailableComputePass)
                    {
                        bAlreadyTracked = true;
                        break;
                    }
                if (!bAlreadyTracked)
                    CurrentExecutionComputePasses.Add(AvailableComputePass);
            }

            if (!bPassSucceeded || !bPassCompleted || !bResourcesPrepared)
            {
                if (Context.ActiveComputePass)
                    Context.ActiveComputePass->Abort();
                if (bPassCompleted)
                    UpdatePassResourceStates(Desc);
                StoreCurrentComputePasses();
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore/RDG] Compute pass '{}' failed, skipped preparation, or did not submit.",
                    Desc.Name.CStr());
                return false;
            }
        }
        else
        {
            const bool bOutputWasWritten = !RenderTargetOutput
                || (Context.bBeganRenderPass && Context.ActiveOutput
                    && Context.ActiveOutput->GetRenderTargetResource() == DeclaredOutputTarget
                    && Context.bEndedRenderPass && Context.bRenderPassSucceeded);
            bPassCompleted = !Context.ActiveRenderPass && !Context.ActiveComputePass
                && bOutputWasWritten
                && !(Context.bBeganRenderPass && !Context.bEndedRenderPass);

            if (Context.bPreviousComputeDependenciesQueued)
                bPreviousComputeWaitConsumed = true;

            if (Context.bBeganRenderPass && Context.bEndedRenderPass
                && Context.bRenderPassSucceeded && DeclaredOutputTarget)
            {
                ExecutedGraphicsPasses[static_cast<int32_t>(PassIndex)] =
                    DeclaredOutputTarget->GetPrimaryPass();
            }

            if (!bPassSucceeded || !bPassCompleted || !bResourcesPrepared)
            {
                if (Context.ActiveRenderPass)
                    Context.AbortRenderPass();
                Context.DiscardPreparedResourceBarriers();
                if (Context.bBeganRenderPass && Context.bEndedRenderPass
                    && Context.bRenderPassSucceeded)
                    UpdatePassResourceStates(Desc);
                StoreCurrentComputePasses();
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore/RDG] Graphics pass '{}' failed, skipped preparation, or left its render pass unfinished.",
                    Desc.Name.CStr());
                return false;
            }
        }

        Context.DiscardPreparedResourceBarriers();
        UpdatePassResourceStates(Desc);
    }

    StoreCurrentComputePasses();
    return true;
}

void FRDGBuilder::ReleaseAll()
{
    if (bExecuting)
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore/RDG] Cannot release graph resources while Execute() is running.");
        return;
    }
    Passes.Empty();
    Textures.Empty();
}

void FRDGBuilder::ClearPool()
{
    if (bExecuting)
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore/RDG] Cannot clear the transient pool while Execute() is running.");
        return;
    }
    if (PoolDevice && PoolDevice->IsInitialized())
        PoolDevice->WaitIdle();
    PooledTargets.Empty();
    PreviousExecutionComputePasses.Empty();
    ComputePassPool.Empty();
    ComputeFrameIndex = 0;
    PoolDevice = nullptr;
}
