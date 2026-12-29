#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/RenderDevice.h"
#include "RenderCore/RenderState.h"
#include "RHI/RHIDevice.h"
#include "HAL/NativeWindowHandle.h"
#include "HAL/PixelFormat.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "RenderCore/Texture.h"
#include "Templates/SmartPointer.h"

#include <cstdint>
#include <vector>

class FRenderTargetResource;
class FVertexBuffer;
class FIndexBuffer;
class FStorageBuffer;
class FShaderProgram;
struct FShaderProgramParameter;
class FShaderUniform;
class FComputePass;

struct FRenderTargetResourceDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    EPixelFormat ColorFormat = EPixelFormat::BGRA8;
    // Additional offscreen color attachments. ColorFormat remains attachment 0.
    TArray<EPixelFormat> AdditionalColorFormats;
    EPixelFormat DepthFormat = EPixelFormat::D24S8;
    bool bWindow = false;
    bool bVSync = false;
    bool bColorStorage = false;
    bool bSampleableDepth = false;
    FNativeWindowHandle Window;
};

// RenderCore pass facade. It records explicit command lists and submits them to
// the graphics queue; there is no immediate-mode backend pass.
class RenderCore_API FRenderPass
{
public:
    ~FRenderPass();
    FRenderPass(const FRenderPass&) = delete;
    FRenderPass& operator=(const FRenderPass&) = delete;

    bool IsValid() const;
    bool IsRecording() const { return bRecording; }
    FRenderDevice* GetRenderDevice() const;
    bool Begin(
        FRenderTargetResource& Target,
        const FIntRect& Viewport,
        bool bClear = true,
        bool bGraphManagedDepthTransitions = false);
    void SetClearColor(const FLinearColor& Color);
    void Clear();
    // Changes the active pass scissor in target pixel coordinates.
    bool SetScissor(const FIntRect& Rect);
    bool PrepareResourceBarrier(IRHIResource& Resource,
        ERHIResourceState Before, ERHIResourceState After);
    // Validates a batch before appending any barriers, so a failed preparation
    // cannot leave a partially queued transition set on this pass.
    bool PrepareResourceBarriers(const TArray<FRHIResourceBarrierDesc>& Barriers);
    // Drops barriers that were prepared but whose pass never began recording.
    void DiscardPreparedResourceBarriers();
    void SetPipelineState(const FRHIPipelineState& State);
    void SetPipelineState(const FRenderPipelineState& State);

    // Reference overloads borrow resources; callers must keep them alive until
    // the pass's frame fence completes. Shared overloads retain them per frame.
    // Binding calls report failure so draw emitters can avoid caching state that
    // was not actually established.
    bool BindProgram(FShaderProgram& Program);
    bool BindProgram(FShaderProgram& Program, const TArray<uint32_t>& UniformBufferSizes);
    bool BindProgram(const TSharedPtr<FShaderProgram>& Program);
    bool BindProgram(const TSharedPtr<FShaderProgram>& Program,
        const TArray<uint32_t>& UniformBufferSizes);
    void RetainProgram(const TSharedPtr<FShaderProgram>& Program);
    bool BindVertexBuffer(FVertexBuffer& Buffer);
    bool BindVertexBuffer(const TSharedPtr<FVertexBuffer>& Buffer);
    bool BindIndexBuffer(FIndexBuffer& Buffer);
    bool BindIndexBuffer(const TSharedPtr<FIndexBuffer>& Buffer);
    // Queue an indirect-argument buffer for the UAV -> indirect transition.
    // This must be called before Begin(); the shared overload retains its owner
    // through this pass's frame fence.
    bool PrepareIndirectBuffer(FStorageBuffer& Buffer);
    bool PrepareIndirectBuffer(const TSharedPtr<FStorageBuffer>& Buffer);
    // Add a timeline dependency on a submitted compute pass. Call after Begin()
    // and before End(); the compute pass must remain alive through submission.
    bool WaitForComputePass(const FComputePass& ComputePass);
    bool WaitForComputePass(const TSharedPtr<FComputePass>& ComputePass);
    bool BindTexture(uint8_t Stage, const FShaderUniform& Sampler, FTexture& Texture);
    bool BindTexture(uint8_t Stage, const FShaderUniform& Sampler, const TSharedPtr<FTexture>& Texture);
    bool SetUniform(const FShaderUniform& Uniform, const void* Data, uint16_t Count = 1);
    // Variant for callers that already validated and resolved the reflected
    // uniform parameter (used by draw-packet emission).
    bool SetUniformResolved(const FShaderProgramParameter& Parameter,
        const void* Data, uint32_t UploadSize);
    // Allocates a fresh frame-scoped uniform slice for the currently bound
    // program without rebinding its pipeline. When bPreservePreviousValues is
    // set, the previous draw's uniform contents for that program seed the new
    // slice so consecutive draws only upload uniforms that actually changed.
    bool BeginDrawUniforms(bool bPreservePreviousValues = false);
    bool BeginDrawUniforms(bool bPreservePreviousValues,
        const TArray<uint32_t>& UniformBufferSizes);
    bool BeginDrawUniforms(bool bPreservePreviousValues,
        const TArray<uint32_t>& UniformBufferSizes,
        const TArray<uint8_t>& ChangedUniformBuffers);
    bool Draw(uint32_t VertexCount, uint32_t FirstVertex = 0);
    bool DrawInstanced(uint32_t VertexCount, uint32_t InstanceCount,
        uint32_t FirstVertex = 0, uint32_t FirstInstance = 0);
    bool DrawIndexed(uint32_t IndexCount, uint32_t FirstIndex = 0,
        int32_t VertexOffset = 0);
    bool DrawIndexedInstanced(uint32_t IndexCount, uint32_t InstanceCount,
        uint32_t FirstIndex = 0, uint32_t FirstInstance = 0,
        int32_t VertexOffset = 0);
    bool DrawIndexedIndirect(
        FStorageBuffer& Arguments,
        uint64_t Offset = 0,
        uint32_t DrawCount = 1,
        uint32_t Stride = 20);
    bool End(bool bPresentWindowFrame = false);
    // Ends recording without submitting any commands.
    bool Abort();
    bool RefreshProgramBindings(FShaderProgram& Program);

private:
    friend class FRenderTargetResource;
    friend class FShaderProgram;
    friend class FComputePass;
    FRenderPass(IRHIDevice& Device, FRenderTargetResource& Target, const char* DebugName);
    bool CreateFramebufferForPass();
    bool Submit(bool bPresentWindowFrame = false);
    bool AllocateUniformSlices(FShaderProgram& Program, bool bPreservePreviousValues = false,
        const TArray<uint32_t>* RequestedUniformBufferSizes = nullptr,
        const TArray<uint8_t>* ChangedUniformBuffers = nullptr);
    void ResetUniformShadow();
    bool FlushUniformShadow();
    bool WriteUniformData(
        const FShaderProgram& Program,
        int32_t UniformBufferIndex,
        uint32_t Offset,
        const void* Data,
        uint64_t Size);
    void MarkTextureBinding(const FShaderProgram& Program, uint32_t BindingSlot);
    bool PipelineStateEquals(const FRHIPipelineState& A, const FRHIPipelineState& B) const;
    bool VertexLayoutEquals(const FRHIVertexLayout& A, const FRHIVertexLayout& B) const;

    struct FGraphicsPipelineCacheEntry
    {
        const FShaderProgram* Program = nullptr;
        TWeakPtr<FShaderProgram> ProgramOwner;
        bool bHasProgramOwner = false;
        IRHIShaderModule* VertexShader = nullptr;
        IRHIShaderModule* FragmentShader = nullptr;
        FRHIPipelineState State;
        FRHIVertexLayout VertexLayout;
        TUniquePtr<IRHIGraphicsPipeline> Pipeline;
    };

    IRHIDevice* Device = nullptr;
    FRenderTargetResource* Target = nullptr;
    struct FUniformBindingSlice
    {
        const FShaderProgram* Program = nullptr;
        IRHIBuffer* Buffer = nullptr;
        uint32_t RegisterSpace = 0;
        uint32_t Binding = 0;
        uint32_t UniformBufferIndex = 0;
        uint64_t Offset = 0;
        uint64_t Size = 0;
        uint32_t UploadBlockIndex = 0;
        bool bPerView = false;
        // True when this allocation reuses the previous draw's slice/contents.
        bool bPreservedSlice = false;
    };

    struct FFrameResources
    {
        struct FUniformUploadBlock
        {
            TUniquePtr<IRHIBuffer> Buffer;
            uint64_t Capacity = 0;
            uint64_t Offset = 0;
            // Marks byte chunks (16-byte granularity) that may contain
            // non-zero data; all other chunks are guaranteed zero.
            std::vector<uint64_t> DirtyChunks;
            // True while this frame/pass owns an explicit backend write mapping.
            bool bUpdateBatchActive = false;
            // True when DirtyChunks contains ranges that must be cleared before
            // this block is reused by a later frame.
            bool bHasDirtyData = false;
        };

        TUniquePtr<IRHICommandAllocator> Allocator;
        TUniquePtr<IRHICommandList> CommandList;
        TUniquePtr<IRHIFence> Fence;
        IRHIFramebuffer* ActiveFramebuffer = nullptr;
        // Reused after this frame slot's fence completes to avoid per-pass
        // temporary heap allocations while assembling resource barriers.
        TArray<FRHIResourceBarrierDesc> BeginBarriers;
        TArray<FRHIResourceBarrierDesc> EndBarriers;
        // Upload blocks are reused only after this frame slot's fence completes.
        TArray<FUniformUploadBlock> UniformUploadBlocks;
        uint32_t ActiveUniformUploadBlockIndex = 0;
        TArray<FUniformBindingSlice> ActiveUniformSlices;
        TArray<TSharedPtr<FVertexBuffer>> RetainedVertexBuffers;
        TArray<TSharedPtr<FIndexBuffer>> RetainedIndexBuffers;
        TArray<TSharedPtr<FStorageBuffer>> RetainedStorageBuffers;
        TArray<TSharedPtr<FComputePass>> RetainedComputePasses;
        TArray<TSharedPtr<FTexture>> RetainedTextures;
        TArray<TSharedPtr<FShaderProgram>> RetainedPrograms;
        struct FProgramBindingCache
        {
            const FShaderProgram* Program = nullptr;
            // Keep shared programs alive while persistent binding sets refer to
            // their reflected layouts. Borrowed programs are not cached across slots.
            TSharedPtr<FShaderProgram> ProgramOwner;
            uint64_t ResourceGeneration = 0;
            TArray<IRHIBuffer*> DynamicUniformBuffers;
            TArray<uint32_t> DynamicUniformSizes;
            TArray<TUniquePtr<IRHIBindingSet>> BindingSets;
        };
        TArray<FProgramBindingCache> ProgramBindingCaches;
        uint64_t FenceValue = 0;
    };

    struct FPendingIndirectBuffer
    {
        FStorageBuffer* Buffer = nullptr;
        TSharedPtr<FStorageBuffer> Owner;
    };
    TArray<FPendingIndirectBuffer> PendingIndirectBuffers;
    TArray<FRHIResourceBarrierDesc> PendingGraphBarriers;
    TArray<FRHIQueueFencePoint> PendingComputeWaits;

    static constexpr uint32_t FrameResourceCount = 3;
    FFrameResources& GetActiveFrameResources()
    {
        return FrameResources[static_cast<int32_t>(ActiveFrameIndex)];
    }
    IRHICommandQueue* Queue = nullptr;
    TArray<FFrameResources> FrameResources;
    // Reused while constructing the active draw's uniform slices.
    TArray<FUniformBindingSlice> ScratchUniformSlices;
    uint32_t NextFrameIndex = 0;
    uint32_t ActiveFrameIndex = 0;
    bool bHasActiveFrame = false;
    IRHITextureView* AcquiredColorImage = nullptr;
    TArray<FGraphicsPipelineCacheEntry> PipelineCache;
    // Reused by every draw; Empty() preserves capacity between draws and frames.
    TArray<FRHIBindingOffset> ScratchDynamicOffsets;
    TArray<IRHIBuffer*> ScratchDynamicUniformBuffers;
    TArray<uint32_t> ScratchUniformBufferSizes;
    // CPU shadow of the active program's frame-scoped uniform slices, used to
    // seed a new draw's slice when consecutive draws share a program. Stored in
    // flat reusable storage so per-draw allocation is avoided.
    std::vector<uint8_t> ActiveUniformShadow;
    std::vector<uint64_t> ActiveUniformShadowOffsets;
    std::vector<uint64_t> ActiveUniformShadowSizes;
    std::vector<uint64_t> ActiveUniformShadowDirty;
    std::vector<uint64_t> ActiveUniformShadowValid;
    const FShaderProgram* ActiveUniformShadowProgram = nullptr;
    bool bUniformSliceNeedsUpload = false;
    // Device capabilities used by per-draw uniform allocation, cached once
    // because querying them through the RHI interface is not free.
    uint64_t ConstantBufferOffsetAlignment = 1;
    uint64_t MaxBufferSize = 0;
    // Zero-filled scratch reused for initializing upload blocks and clearing
    // stale dirty uniform ranges. Never written after being zeroed.
    std::vector<uint8_t> ScratchZeroBytes;
    TArray<uint32_t> CurrentBoundTextureSlots;
    IRHIGraphicsPipeline* CurrentPipeline = nullptr;
    FShaderProgram* CurrentProgram = nullptr;
    FVertexBuffer* CurrentVertexBuffer = nullptr;
    uint64_t CurrentVertexBufferGeneration = 0;
    FIndexBuffer* CurrentIndexBuffer = nullptr;
    uint64_t CurrentIndexBufferGeneration = 0;
    const FShaderProgram* BoundPipelineProgram = nullptr;
    uint64_t BoundPipelineProgramGeneration = 0;
    FRHIPipelineState BoundPipelineState;
    FRHIVertexLayout BoundPipelineLayout;
    bool bHasBoundPipeline = false;
    FRHIPipelineState PipelineState;
    FRHIColor ClearColor{0.055f, 0.065f, 0.085f, 1.0f};
    bool bRecording = false;
    bool bGraphManagedDepthTransitions = false;
    bool bWindowPass = false;
    const char* DebugName = nullptr;

    // Low-frequency timing diagnostics. Timing calls are made only on sampled passes.
    uint64_t PerformanceDiagnosticFrame = 0;
    bool bCapturePerformance = false;
    double PerformancePassStartSeconds = 0.0;
    double PerformanceFenceWaitMilliseconds = 0.0;
    double PerformanceBindingCacheResetMilliseconds = 0.0;
    double PerformanceFramebufferCreateMilliseconds = 0.0;
    double PerformanceBindingSetCreateMilliseconds = 0.0;
    double PerformanceQueueSubmitMilliseconds = 0.0;
    double PerformancePresentMilliseconds = 0.0;
    uint32_t PerformanceBindingSetCreateCount = 0;
};

// Renderer-owned target. A window target owns a native surface and swapchain;
// an offscreen target owns textures and a framebuffer. They are separate paths.
class RenderCore_API FRenderTargetResource
{
public:
    FRenderTargetResource() = default;
    ~FRenderTargetResource();
    FRenderTargetResource(const FRenderTargetResource&) = delete;
    FRenderTargetResource& operator=(const FRenderTargetResource&) = delete;

    bool Create(FRenderDevice& InDevice, const FRenderTargetResourceDesc& Desc);
    void Destroy();
    bool IsValid() const;
    bool BeginFrame();
    bool EndFrame();
    bool IsFrameActive() const { return bFrameActive; }
    bool IsWindowTarget() const { return bWindowTarget; }
    uint32_t GetWidth() const { return Width; }
    uint32_t GetHeight() const { return Height; }
    FIntPoint GetSize() const { return FIntPoint(static_cast<int32_t>(Width), static_cast<int32_t>(Height)); }
    FIntRect GetRect() const { return FIntRect(0, 0, static_cast<int32_t>(Width), static_cast<int32_t>(Height)); }
    float GetAspectRatio() const;
    bool Resize(uint32_t Width, uint32_t Height);

    TUniquePtr<FRenderPass> CreatePass(const char* DebugName);
    FRenderPass* GetPrimaryPass() const { return PrimaryPass.Get(); }
    void SetClearColor(const FLinearColor& Color) { ClearColor = Color; }
    const FLinearColor& GetClearColor() const { return ClearColor; }
    FTexture* GetColorTexture(uint32_t Attachment = 0)
    {
        if (Attachment == 0)
            return ColorTexture.IsValid() ? &ColorTexture : nullptr;
        const uint32_t Index = Attachment - 1;
        return Index < static_cast<uint32_t>(AdditionalColorTextures.Num())
            ? AdditionalColorTextures[static_cast<int32_t>(Index)].Get() : nullptr;
    }
    const FTexture* GetColorTexture(uint32_t Attachment = 0) const
    {
        if (Attachment == 0)
            return ColorTexture.IsValid() ? &ColorTexture : nullptr;
        const uint32_t Index = Attachment - 1;
        return Index < static_cast<uint32_t>(AdditionalColorTextures.Num())
            ? AdditionalColorTextures[static_cast<int32_t>(Index)].Get() : nullptr;
    }
    uint32_t GetNumColorAttachments() const
    {
        return ((bWindowTarget || ColorTexture.IsValid()) && ColorFormat != ERHIFormat::Unknown
            ? 1u : 0u) + static_cast<uint32_t>(AdditionalColorTextures.Num());
    }
    ERHIFormat GetColorFormat(uint32_t Attachment) const
    {
        if (Attachment == 0)
            return ColorFormat;
        const uint32_t Index = Attachment - 1;
        return Index < static_cast<uint32_t>(AdditionalColorFormats.Num())
            ? AdditionalColorFormats[static_cast<int32_t>(Index)] : ERHIFormat::Unknown;
    }
    FTexture* GetDepthTexture() { return DepthTexture.IsValid() ? &DepthTexture : nullptr; }
    const FTexture* GetDepthTexture() const { return DepthTexture.IsValid() ? &DepthTexture : nullptr; }
    void Clear();
    FRenderDevice* GetRenderDevice() const { return RenderDevice; }
    ERHIFormat GetColorFormat() const { return ColorFormat; }
    ERHIFormat GetDepthFormat() const { return DepthFormat; }
    ERHIResourceState GetColorResourceState(uint32_t Attachment = 0) const
    {
        if (Attachment == 0)
            return ColorState;
        const uint32_t Index = Attachment - 1;
        return Index < static_cast<uint32_t>(AdditionalColorStates.Num())
            ? AdditionalColorStates[static_cast<int32_t>(Index)] : ERHIResourceState::Undefined;
    }
    ERHIResourceState GetDepthResourceState() const { return DepthState; }
    void SetDepthResourceState(ERHIResourceState State) { DepthState = State; }
    bool GetColorAttachmentDesc(uint32_t Attachment, FTextureDesc& OutDesc) const;
    bool HasInitializedAttachmentContents() const
    {
        if (ColorTexture.GetRHITextureView()
            && ColorState == ERHIResourceState::Undefined)
            return false;
        for (ERHIResourceState State : AdditionalColorStates)
            if (State == ERHIResourceState::Undefined)
                return false;
        if (DepthTexture.GetRHITextureView()
            && DepthState == ERHIResourceState::Undefined)
            return false;
        return true;
    }

private:
    friend class FRenderPass;
    bool CreateDepthAttachment();
    bool RecreateOffscreenAttachments();
    IRHITextureView* AcquireColorAttachment(FRenderPass& Pass);
    IRHIFramebuffer* FindOrCreateWindowFramebuffer(
        IRHITextureView* ColorImage,
        uint32_t ImageIndex,
        const char* DebugName);

    FRenderDevice* RenderDevice = nullptr;
    IRHIDevice* Device = nullptr;
    struct FWindowFrameResources
    {
        TUniquePtr<IRHICommandAllocator> Allocator;
        TUniquePtr<IRHICommandList> CommandList;
        TUniquePtr<IRHIFence> Fence;
        uint64_t FenceValue = 0;
    };

    static constexpr uint32_t WindowFrameResourceCount = 3;
    FWindowFrameResources& GetActiveWindowFrameResources()
    {
        return WindowFrameResources[static_cast<int32_t>(ActiveWindowFrameIndex)];
    }

    IRHICommandQueue* GraphicsQueue = nullptr;
    TArray<FWindowFrameResources> WindowFrameResources;
    uint32_t NextWindowFrameIndex = 0;
    uint32_t ActiveWindowFrameIndex = 0;
    bool bHasActiveWindowFrame = false;
    IRHITextureView* AcquiredColorImage = nullptr;
    IRHIFence* AcquiredImageFence = nullptr;
    uint32_t AcquiredImageIndex = 0;
    bool bAcquireFenceConsumed = false;
    ERHIResourceState AcquiredColorState = ERHIResourceState::Undefined;
    TArray<ERHIResourceState> SwapChainImageStates;
    bool bFrameActive = false;
    TUniquePtr<IRHISurface> Surface;
    TUniquePtr<IRHISwapChain> SwapChain;
    TUniquePtr<IRHIFramebuffer> Framebuffer;
    struct FWindowFramebufferCacheEntry
    {
        uint32_t ImageIndex = 0;
        IRHITextureView* ColorImage = nullptr;
        IRHITextureView* DepthView = nullptr;
        TUniquePtr<IRHIFramebuffer> Framebuffer;
    };
    // Swapchain-image framebuffers are immutable and reusable across every
    // pass targeting this Surface-owned window target.
    TArray<FWindowFramebufferCacheEntry> WindowFramebuffers;
    FTexture ColorTexture;
    TArray<TUniquePtr<FTexture>> AdditionalColorTextures;
    TArray<ERHIFormat> AdditionalColorFormats;
    TArray<ERHIResourceState> AdditionalColorStates;
    FTexture DepthTexture;
    TUniquePtr<FRenderPass> PrimaryPass;
    FLinearColor ClearColor{0.055f, 0.065f, 0.085f, 1.0f};
    ERHIResourceState ColorState = ERHIResourceState::Undefined;
    ERHIResourceState DepthState = ERHIResourceState::Undefined;
    ERHIFormat ColorFormat = ERHIFormat::BGRA8Unorm;
    ERHIFormat DepthFormat = ERHIFormat::D24S8;
    uint32_t Width = 0;
    uint32_t Height = 0;
    bool bWindowTarget = false;
    bool bColorStorage = false;
    bool bSampleableDepth = false;
    uint64_t PerformanceDiagnosticFrame = 0;
};
