#pragma once

#include "RenderCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Delegates/Delegate.h"
#include "RenderCore/RenderTargetResource.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

class FRDGBuilder;
class FRDGPassContext;

class RenderCore_API FRDGResource
{
public:
    virtual ~FRDGResource();
    FRDGResource(const FRDGResource&) = delete;
    FRDGResource& operator=(const FRDGResource&) = delete;
protected:
    FRDGResource() = default;
};

class RenderCore_API IPoolRenderTarget
{
public:
    virtual ~IPoolRenderTarget();
    IPoolRenderTarget(const IPoolRenderTarget&) = delete;
    IPoolRenderTarget& operator=(const IPoolRenderTarget&) = delete;
    virtual const FTextureDesc& GetDesc() const = 0;
    virtual FTexture* GetTexture() = 0;
    virtual const FTexture* GetTexture() const = 0;
    virtual FRenderTargetResource* GetRenderTargetResource() { return nullptr; }
    virtual ERHIResourceState GetCurrentState() const = 0;
    virtual void SetCurrentState(ERHIResourceState State) = 0;
protected:
    IPoolRenderTarget() = default;
};

class RenderCore_API FRDGTexture final : public FRDGResource
{
public:
    explicit FRDGTexture(const FTextureDesc& InDesc) : Desc(InDesc) {}
    const FTextureDesc& GetDesc() const { return Desc; }
    FTexture* GetTexture();
    const FTexture* GetTexture() const;
    FRenderTargetResource* GetRenderTargetResource() const;
    ERHIResourceState GetCurrentState() const
    {
        if (ExternalTarget)
        {
            return bExternalDepthAttachment
                ? ExternalTarget->GetDepthResourceState()
                : ExternalTarget->GetColorResourceState(ExternalColorAttachmentIndex);
        }
        return PooledTarget.IsValid() ? PooledTarget->GetCurrentState() : CurrentState;
    }
private:
    friend class FRDGBuilder;
    friend class FRDGPassContext;
    FTextureDesc Desc;
    FRDGBuilder* Owner = nullptr;
    int32_t GraphIndex = -1;
    TSharedPtr<IPoolRenderTarget> PooledTarget;
    FTexture* ExternalTexture = nullptr;
    FRenderTargetResource* ExternalTarget = nullptr;
    uint32_t ExternalColorAttachmentIndex = 0;
    bool bExternalDepthAttachment = false;
    bool bExternal = false;
    ERHIResourceState CurrentState = ERHIResourceState::Undefined;
};

using FRDGTextureRef = FRDGTexture*;

enum class ERDGResourceAccess : uint8_t { Read, Write, ReadWrite };
enum class ERDGPassType : uint8_t { Graphics, Compute };

struct FRDGTextureAccess
{
    FRDGTextureRef Texture = nullptr;
    ERDGResourceAccess Access = ERDGResourceAccess::Read;
    // Requested state for reads and non-attachment resources. Color and depth
    // attachments use the target resource's own frame-safe state transitions.
    ERHIResourceState State = ERHIResourceState::ShaderResource;
};

struct FRDGPassDesc
{
    FString Name;
    ERDGPassType Type = ERDGPassType::Graphics;
    TArray<FRDGTextureAccess> Textures;
    // Explicit dependencies are pass indices returned by AddPass and must refer
    // to passes already added to this builder.
    TArray<uint32_t> Dependencies;
    TDelegate<bool(FRDGPassContext&)> Execute;
};

class RenderCore_API FRDGPassContext
{
public:
    FRenderDevice& GetRenderDevice() const { return Device; }
    const FString& GetPassName() const { return PassName; }
    // Returns resources only when they were declared in this pass.
    FTexture* GetTexture(FRDGTextureRef Texture) const;
    FRenderTargetResource* GetRenderTargetResource(FRDGTextureRef Texture) const;

    // Queues graph-declared resource transitions on a render pass. Call before
    // Begin(); the barriers are recorded before the native render pass begins.
    // Every pass with declared texture accesses must prepare them (or use
    // BeginRenderPass, which prepares its declared accesses automatically).
    bool Prepare(FRenderPass& Pass) const;
    // Compute accesses are transitioned in the compute command list before dispatch.
    bool Prepare(FComputePass& Pass) const;

    // Begins the compute command list assigned to this graph pass. The graph
    // resolves queue dependencies and prepares all declared texture transitions.
    FComputePass* BeginComputePass();
    bool EndComputePass();

    // Begins the graph-owned render target declared as a write in this pass.
    // The returned pass is target-owned and remains reusable across frames.
    FRenderPass* BeginRenderPass(FRDGTextureRef Output, bool bClear = true);
    FRenderPass* BeginRenderPass(
        FRDGTextureRef Output, const FIntRect& Viewport, bool bClear = true);
    bool EndRenderPass(bool bPresentWindowFrame = false);
    bool AbortRenderPass();

private:
    void DiscardPreparedResourceBarriers();
    friend class FRDGBuilder;
    FRDGPassContext(FRenderDevice& InDevice, const FString& InPassName,
        const TArray<FRDGTextureAccess>& InTextures,
        bool bInComputePass,
        FComputePass* InAvailableComputePass,
        const TArray<FComputePass*>& InComputeDependencies,
        const TArray<FRenderPass*>& InGraphicsDependencies,
        const TArray<FComputePass*>& InPreviousFrameComputeDependencies,
        uint64_t InPreviousGraphicsRetirementValue);
    const FRDGTextureAccess* FindAccess(FRDGTextureRef Texture) const;

    FRenderDevice& Device;
    FString PassName;
    const TArray<FRDGTextureAccess>& Textures;
    bool bComputePass = false;
    FComputePass* AvailableComputePass = nullptr;
    FComputePass* ActiveComputePass = nullptr;
    TArray<FComputePass*> ComputeDependencies;
    TArray<FRenderPass*> GraphicsDependencies;
    TArray<FComputePass*> PreviousFrameComputeDependencies;
    uint64_t PreviousGraphicsRetirementValue = 0;
    FRenderPass* ActiveRenderPass = nullptr;
    mutable FRenderPass* PreparedRenderPass = nullptr;
    FRDGTextureRef ActiveOutput = nullptr;
    bool bBeganRenderPass = false;
    bool bEndedRenderPass = false;
    bool bRenderPassSucceeded = true;
    bool bBeganComputePass = false;
    bool bEndedComputePass = false;
    bool bComputePassSucceeded = true;
    bool bPreviousComputeDependenciesQueued = false;
    mutable bool bPrepared = false;
};

class RenderCore_API FRDGBuilder
{
public:
    FRDGBuilder();
    ~FRDGBuilder();
    FRDGBuilder(const FRDGBuilder&) = delete;
    FRDGBuilder& operator=(const FRDGBuilder&) = delete;

    FRDGTextureRef CreateTexture(const FTextureDesc& Desc);
    // Registers a target-owned texture without taking ownership. The external
    // texture and optional target must outlive graph execution.
    FRDGTextureRef RegisterExternalTexture(
        FTexture& Texture,
        ERHIResourceState InitialState = ERHIResourceState::ShaderResource,
        FRenderTargetResource* Target = nullptr,
        uint32_t ColorAttachmentIndex = 0);
    FRDGTextureRef RegisterExternalRenderTarget(
        FRenderTargetResource& Target, uint32_t ColorAttachmentIndex = 0);
    FRDGTextureRef RegisterExternalDepthTexture(FRenderTargetResource& Target);
    bool AddPass(const FRDGPassDesc& Desc, uint32_t* OutPassIndex = nullptr);
    bool Execute(FRenderDevice& Device);

    // Drops graph-local handles and callbacks, retaining compatible pooled
    // allocations for the next graph execution. Mutations are rejected during Execute().
    void ReleaseAll();
    // Explicit pool purge. Call while the original FRenderDevice is still alive;
    // pooled resources hold backend allocations owned by that device.
    void ClearPool();

    int32_t GetNumTextures() const { return Textures.Num(); }
    int32_t GetNumPasses() const { return Passes.Num(); }
    int32_t GetNumPooledTargets() const { return PooledTargets.Num(); }

private:
    friend class FRDGPassContext;
    TSharedPtr<IPoolRenderTarget> AcquirePooledTarget(
        FRenderDevice& Device, const FTextureDesc& Desc);

    TArray<TUniquePtr<FRDGTexture>> Textures;
    TArray<TUniquePtr<struct FRDGPass>> Passes;
    TArray<TSharedPtr<IPoolRenderTarget>> PooledTargets;
    // Reused command/fence slots keep compute submission asynchronous across frames.
    TArray<TUniquePtr<FComputePass>> ComputePassPool;
    TArray<FComputePass*> PreviousExecutionComputePasses;
    uint32_t ComputeFrameIndex = 0;
    FRenderDevice* PoolDevice = nullptr;
    bool bExecuting = false;
};
