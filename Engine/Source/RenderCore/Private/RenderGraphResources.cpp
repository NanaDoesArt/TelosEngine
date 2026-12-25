#include "RenderCore/RenderGraphResources.h"

#include "Core.h"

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

FTexture* FRDGTexture::GetTexture() const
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
    const TArray<FRDGTextureAccess>& InTextures)
    : Device(InDevice), PassName(InPassName), Textures(InTextures)
{
}

FTexture* FRDGPassContext::GetTexture(FRDGTextureRef Texture) const
{
    return Texture ? Texture->GetTexture() : nullptr;
}

FRenderTargetResource* FRDGPassContext::GetRenderTargetResource(FRDGTextureRef Texture) const
{
    return Texture ? Texture->GetRenderTargetResource() : nullptr;
}

bool FRDGPassContext::Prepare(FRenderPass& Pass) const
{
    if (Pass.GetRenderDevice() != &Device)
        return false;

    for (const FRDGTextureAccess& Access : Textures)
    {
        FRDGTexture* Texture = Access.Texture;
        if (!Texture || !Texture->GetTexture() || !Texture->GetTexture()->IsValid())
            return false;

        // The active attachment transitions through the target's own state tracker.
        if (Texture == ActiveOutput)
            continue;

        if (IsDepthFormat(Texture->Desc.Format) && !Texture->Desc.bSampleable
            && IsReadAccess(Access.Access))
            return false;

        if (Texture->Desc.bRenderTarget && IsReadAccess(Access.Access)
            && Access.State != GetRenderTargetFinalState(Texture->Desc))
            return false;

        const ERHIResourceState Before = Texture->CurrentState;
        if (Before == Access.State)
            continue;

        IRHITextureView* View = Texture->GetTexture()->GetRHITextureView();
        if (!View || !Pass.PrepareResourceBarrier(*View, Before, Access.State))
            return false;
    }
    return true;
}

FRenderPass* FRDGPassContext::BeginRenderPass(FRDGTextureRef Output, bool bClear)
{
    if (ActiveRenderPass || !Output || !Output->GetRenderTargetResource())
        return nullptr;

    bool bDeclaredWritable = false;
    for (const FRDGTextureAccess& Access : Textures)
        if (Access.Texture == Output && IsWriteAccess(Access.Access))
            bDeclaredWritable = true;
    if (!bDeclaredWritable)
        return nullptr;

    FRenderTargetResource* Target = Output->GetRenderTargetResource();
    FRenderPass* Pass = Target->GetPrimaryPass();
    if (!Pass)
        return nullptr;

    ActiveOutput = Output;
    if (!Prepare(*Pass) || !Pass->Begin(*Target, Target->GetRect(), bClear))
    {
        ActiveOutput = nullptr;
        return nullptr;
    }

    ActiveRenderPass = Pass;
    bBeganRenderPass = true;
    bEndedRenderPass = false;
    bRenderPassSucceeded = true;
    return Pass;
}

bool FRDGPassContext::EndRenderPass()
{
    if (!ActiveRenderPass || !bBeganRenderPass || bEndedRenderPass)
        return false;

    bRenderPassSucceeded = ActiveRenderPass->End(false);
    ActiveRenderPass = nullptr;
    bEndedRenderPass = true;
    return bRenderPassSucceeded;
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
    Textures.Add(eastl::move(Texture));
    return Textures[Textures.Num() - 1].Get();
}

FRDGTextureRef FRDGBuilder::RegisterExternalTexture(
    FTexture& Texture,
    ERHIResourceState InitialState,
    FRenderTargetResource* Target)
{
    if (bExecuting || !Texture.IsValid())
        return nullptr;
    if (Target && (!Target->IsValid() || Target->GetColorTexture() != &Texture))
        return nullptr;

    // Repeated registrations of the same target must share one logical graph
    // handle; otherwise dependency tracking could miss read/write hazards.
    for (const TUniquePtr<FRDGTexture>& Existing : Textures)
    {
        if (Existing->bExternal && Existing->ExternalTexture == &Texture
            && Existing->ExternalTarget == Target)
        {
            return Existing.Get();
        }
    }

    TUniquePtr<FRDGTexture> GraphTexture(new FRDGTexture(Texture.GetDesc()));
    GraphTexture->Owner = this;
    GraphTexture->ExternalTexture = &Texture;
    GraphTexture->ExternalTarget = Target;
    GraphTexture->bExternal = true;
    GraphTexture->CurrentState = Target
        ? Target->GetColorResourceState() : InitialState;

    Textures.Add(eastl::move(GraphTexture));
    return Textures[Textures.Num() - 1].Get();
}


bool FRDGBuilder::AddPass(const FRDGPassDesc& Desc, uint32_t* OutPassIndex)
{
    if (bExecuting || !Desc.Execute.IsBound())
        return false;

    for (int32_t Index = 0; Index < Desc.Textures.Num(); ++Index)
    {
        const FRDGTextureAccess& Access = Desc.Textures[Index];
        if (!Access.Texture || Access.Texture->Owner != this
            || Access.State == ERHIResourceState::Undefined)
            return false;

        if (IsDepthFormat(Access.Texture->Desc.Format)
            && IsReadAccess(Access.Access) && !Access.Texture->Desc.bSampleable)
            return false;

        for (int32_t Previous = 0; Previous < Index; ++Previous)
            if (Desc.Textures[Previous].Texture == Access.Texture)
                return false;
    }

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

    bExecuting = true;
    struct FExecutionGuard
    {
        bool& Flag;
        ~FExecutionGuard() { Flag = false; }
    } Guard{bExecuting};

    // Realize all transient resources before invoking any pass callback.
    for (const TUniquePtr<FRDGTexture>& Texture : Textures)
    {
        if (Texture->bExternal)
        {
            if (!Texture->ExternalTexture || !Texture->ExternalTexture->IsValid()
                || !AreTextureDescsEqual(Texture->Desc, Texture->ExternalTexture->GetDesc())
                || (Texture->ExternalTarget
                    && (!Texture->ExternalTarget->IsValid()
                        || Texture->ExternalTarget->GetColorTexture() != Texture->ExternalTexture)))
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore/RDG] An external texture or its target became invalid or changed before graph execution.");
                return false;
            }
            if (Texture->ExternalTarget)
                Texture->CurrentState = Texture->ExternalTarget->GetColorResourceState();
            continue;
        }

        auto* Existing = Texture->PooledTarget.IsValid()
            ? static_cast<FGraphPooledRenderTarget*>(Texture->PooledTarget.Get()) : nullptr;
        if (!Existing || !Existing->IsCompatible(Device, Texture->Desc))
        {
            Texture->PooledTarget = AcquirePooledTarget(Device, Texture->Desc);
            Texture->CurrentState = ERHIResourceState::Undefined;
        }
        if (!Texture->PooledTarget.IsValid()
            || !Texture->GetTexture() || !Texture->GetTexture()->IsValid())
        {
            TELOS_LOG(LogCore, Warning, "[RenderCore/RDG] Failed to realize transient texture.");
            return false;
        }
        // A new logical graph handle may reuse an allocation from a previous
        // graph execution. Continue from the allocation's actual last state.
        Texture->CurrentState = Texture->PooledTarget->GetCurrentState();
    }

    const uint32_t PassCount = static_cast<uint32_t>(Passes.Num());
    TArray<TArray<uint32_t>> Dependents;
    TArray<uint32_t> Indegree;
    Dependents.SetNum(static_cast<int32_t>(PassCount));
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
            int32_t TextureIndex = -1;
            for (int32_t Index = 0; Index < Textures.Num(); ++Index)
                if (Textures[Index].Get() == Access.Texture)
                {
                    TextureIndex = Index;
                    break;
                }
            if (TextureIndex < 0)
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

    for (uint32_t PassIndex : Schedule)
    {
        FRDGPassDesc& Desc = Passes[static_cast<int32_t>(PassIndex)]->Desc;
        uint32_t RenderTargetWriteCount = 0;
        FRDGTextureRef RenderTargetOutput = nullptr;
        for (const FRDGTextureAccess& Access : Desc.Textures)
        {
            if (IsWriteAccess(Access.Access) && Access.Texture->Desc.bRenderTarget)
            {
                ++RenderTargetWriteCount;
                RenderTargetOutput = Access.Texture;
            }
        }
        if (RenderTargetWriteCount > 1)
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore/RDG] Pass '{}' declares multiple render-target outputs; this executor supports one.",
                Desc.Name.CStr());
            return false;
        }

        FRDGPassContext Context(Device, Desc.Name, Desc.Textures);
        const bool bPassSucceeded = Desc.Execute.Execute(Context);
        const bool bOutputWasWritten = !RenderTargetOutput
            || (Context.bBeganRenderPass && Context.ActiveOutput == RenderTargetOutput
                && Context.bEndedRenderPass && Context.bRenderPassSucceeded);
        if (!bPassSucceeded || Context.ActiveRenderPass || !bOutputWasWritten
            || (Context.bBeganRenderPass && !Context.bEndedRenderPass))
        {
            if (Context.ActiveRenderPass)
                Context.EndRenderPass();

            // EndRenderPass may have submitted successfully even if the callback
            // later reported failure. Keep the pool's state in sync with the
            // target's completed attachment transitions before returning.
            if (Context.bBeganRenderPass && Context.bEndedRenderPass
                && Context.bRenderPassSucceeded)
            {
                for (const FRDGTextureAccess& Access : Desc.Textures)
                {
                    if (!Access.Texture->Desc.bRenderTarget || !IsWriteAccess(Access.Access))
                        continue;
                    Access.Texture->CurrentState = GetRenderTargetFinalState(Access.Texture->Desc);
                    if (Access.Texture->PooledTarget.IsValid())
                        Access.Texture->PooledTarget->SetCurrentState(Access.Texture->CurrentState);
                }
            }

            TELOS_LOG(LogCore, Warning,
                "[RenderCore/RDG] Pass '{}' failed or left its render pass unfinished.",
                Desc.Name.CStr());
            return false;
        }

        for (const FRDGTextureAccess& Access : Desc.Textures)
        {
            FRDGTexture* Texture = Access.Texture;
            if (!Texture->Desc.bRenderTarget)
                Texture->CurrentState = Access.State;
            else if (IsWriteAccess(Access.Access))
                Texture->CurrentState = GetRenderTargetFinalState(Texture->Desc);
            if (Texture->PooledTarget.IsValid())
                Texture->PooledTarget->SetCurrentState(Texture->CurrentState);
        }
    }

    return true;
}

void FRDGBuilder::ReleaseAll()
{
    Passes.Empty();
    Textures.Empty();
}

void FRDGBuilder::ClearPool()
{
    if (PoolDevice && PoolDevice->IsInitialized())
        PoolDevice->WaitIdle();
    PooledTargets.Empty();
    PoolDevice = nullptr;
}
