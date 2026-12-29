#include "RenderCore/RenderTargetResource.h"

#include "Core.h"
#include "HAL/PlatformTime.h"
#include "Logging/ConsoleDashboard.h"
#include "RenderCore/GPUResources.h"
#include "RenderStateConversions.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <vector>

namespace
{
    // Uniform upload blocks track which 16-byte chunks may contain non-zero
    // data. Chunks that are not marked are guaranteed to be zero, so a fresh
    // slice only has to clear stale dirty chunks instead of the whole buffer.
    // The same invariant lets preserved draws copy only the bytes that were
    // actually written by the previous draw.
    constexpr uint64_t UniformDirtyChunkSize = 16;
    constexpr uint64_t UniformDirtyChunksPerWord = 64;
    constexpr uint64_t UniformFullUploadThreshold = 512;

    size_t UniformDirtyWordCount(uint64_t ByteCount)
    {
        const uint64_t ChunkCount =
            (ByteCount + UniformDirtyChunkSize - 1) / UniformDirtyChunkSize;
        return static_cast<size_t>((ChunkCount + UniformDirtyChunksPerWord - 1)
            / UniformDirtyChunksPerWord);
    }

    void ClearUniformDirtyBits(std::vector<uint64_t>& Bits)
    {
        if (!Bits.empty())
        {
            std::memset(Bits.data(), 0, Bits.size() * sizeof(uint64_t));
        }
    }

    void ResizeUniformDirtyBits(std::vector<uint64_t>& Bits, uint64_t ByteCount)
    {
        const size_t Words = UniformDirtyWordCount(ByteCount);
        if (Bits.size() != Words)
            Bits.resize(Words);
    }

    void MarkUniformDirtyRange(
        std::vector<uint64_t>& Bits,
        uint64_t ByteLimit,
        uint64_t Start,
        uint64_t Size)
    {
        if (Size == 0 || Bits.empty() || Start > ByteLimit)
            return;
        const uint64_t ClampedSize = std::min(Size, ByteLimit - Start);
        if (ClampedSize == 0)
            return;

        const uint64_t FirstChunk = Start / UniformDirtyChunkSize;
        const uint64_t ChunkLimit =
            (ByteLimit + UniformDirtyChunkSize - 1) / UniformDirtyChunkSize;
        uint64_t LastChunkExclusive =
            (Start + ClampedSize + UniformDirtyChunkSize - 1) / UniformDirtyChunkSize;
        if (LastChunkExclusive > ChunkLimit)
            LastChunkExclusive = ChunkLimit;
        if (LastChunkExclusive <= FirstChunk)
            return;

        const size_t FirstWord = static_cast<size_t>(FirstChunk / UniformDirtyChunksPerWord);
        const size_t LastWord = static_cast<size_t>(
            (LastChunkExclusive + UniformDirtyChunksPerWord - 1) / UniformDirtyChunksPerWord);
        for (size_t WordIndex = FirstWord; WordIndex < LastWord && WordIndex < Bits.size(); ++WordIndex)
        {
            const uint64_t BaseChunk = static_cast<uint64_t>(WordIndex) * UniformDirtyChunksPerWord;
            const uint64_t LowChunk = FirstChunk > BaseChunk ? FirstChunk - BaseChunk : 0;
            const uint64_t HighChunk = LastChunkExclusive > BaseChunk
                ? std::min<uint64_t>(UniformDirtyChunksPerWord, LastChunkExclusive - BaseChunk)
                : 0;
            if (LowChunk >= HighChunk)
                continue;
            uint64_t Mask = ~uint64_t{0} << LowChunk;
            if (HighChunk < UniformDirtyChunksPerWord)
                Mask &= (uint64_t{1} << HighChunk) - 1;
            Bits[WordIndex] |= Mask;
        }
    }

    // Marks the same byte range dirty in two parallel bitsets (shadow dirty and
    // shadow valid) while computing the chunk mask only once per word.
    void MarkUniformDirtyRangePair(
        std::vector<uint64_t>& BitsA,
        std::vector<uint64_t>& BitsB,
        uint64_t ByteLimit,
        uint64_t Start,
        uint64_t Size)
    {
        if (Size == 0 || BitsA.empty() || BitsA.size() != BitsB.size()
            || Start > ByteLimit)
        {
            return;
        }
        const uint64_t ClampedSize = std::min(Size, ByteLimit - Start);
        if (ClampedSize == 0)
            return;

        const uint64_t FirstChunk = Start / UniformDirtyChunkSize;
        const uint64_t ChunkLimit =
            (ByteLimit + UniformDirtyChunkSize - 1) / UniformDirtyChunkSize;
        uint64_t LastChunkExclusive =
            (Start + ClampedSize + UniformDirtyChunkSize - 1) / UniformDirtyChunkSize;
        if (LastChunkExclusive > ChunkLimit)
            LastChunkExclusive = ChunkLimit;
        if (LastChunkExclusive <= FirstChunk)
            return;

        const size_t FirstWord = static_cast<size_t>(FirstChunk / UniformDirtyChunksPerWord);
        const size_t LastWord = static_cast<size_t>(
            (LastChunkExclusive + UniformDirtyChunksPerWord - 1) / UniformDirtyChunksPerWord);
        for (size_t WordIndex = FirstWord; WordIndex < LastWord && WordIndex < BitsA.size(); ++WordIndex)
        {
            const uint64_t BaseChunk = static_cast<uint64_t>(WordIndex) * UniformDirtyChunksPerWord;
            const uint64_t LowChunk = FirstChunk > BaseChunk ? FirstChunk - BaseChunk : 0;
            const uint64_t HighChunk = LastChunkExclusive > BaseChunk
                ? std::min<uint64_t>(UniformDirtyChunksPerWord, LastChunkExclusive - BaseChunk)
                : 0;
            if (LowChunk >= HighChunk)
                continue;
            uint64_t Mask = ~uint64_t{0} << LowChunk;
            if (HighChunk < UniformDirtyChunksPerWord)
                Mask &= (uint64_t{1} << HighChunk) - 1;
            BitsA[WordIndex] |= Mask;
            BitsB[WordIndex] |= Mask;
        }
    }

    void ClearUniformDirtyBitsInRange(
        std::vector<uint64_t>& Bits,
        uint64_t Start,
        uint64_t Size)
    {
        if (Size == 0 || Bits.empty())
            return;
        const uint64_t End = Start + Size;
        const uint64_t FirstChunk = Start / UniformDirtyChunkSize;
        const uint64_t LastChunkExclusive =
            (End + UniformDirtyChunkSize - 1) / UniformDirtyChunkSize;
        const size_t FirstWord = static_cast<size_t>(FirstChunk / UniformDirtyChunksPerWord);
        const size_t LastWord = static_cast<size_t>(
            (LastChunkExclusive + UniformDirtyChunksPerWord - 1) / UniformDirtyChunksPerWord);
        for (size_t WordIndex = FirstWord; WordIndex < LastWord && WordIndex < Bits.size(); ++WordIndex)
        {
            const uint64_t BaseChunk = static_cast<uint64_t>(WordIndex) * UniformDirtyChunksPerWord;
            const uint64_t LowChunk = FirstChunk > BaseChunk ? FirstChunk - BaseChunk : 0;
            const uint64_t HighChunk = LastChunkExclusive > BaseChunk
                ? std::min<uint64_t>(UniformDirtyChunksPerWord, LastChunkExclusive - BaseChunk)
                : 0;
            if (LowChunk >= HighChunk)
                continue;
            uint64_t Mask = ~uint64_t{0} << LowChunk;
            if (HighChunk < UniformDirtyChunksPerWord)
                Mask &= (uint64_t{1} << HighChunk) - 1;
            Bits[WordIndex] &= ~Mask;
        }
    }

    // Visits contiguous runs of dirty bytes intersecting [ByteStart, ByteEnd).
    // Returns false if the visitor requests an early stop.
    template <typename Visitor>
    bool VisitUniformDirtyRanges(
        const std::vector<uint64_t>& Bits,
        uint64_t ByteStart,
        uint64_t ByteEnd,
        Visitor&& Visit)
    {
        if (ByteEnd <= ByteStart || Bits.empty())
            return true;

        const uint64_t FirstChunk = ByteStart / UniformDirtyChunkSize;
        const uint64_t LastChunkExclusive =
            (ByteEnd + UniformDirtyChunkSize - 1) / UniformDirtyChunkSize;
        const size_t FirstWord = static_cast<size_t>(FirstChunk / UniformDirtyChunksPerWord);
        const size_t LastWord = static_cast<size_t>(
            (LastChunkExclusive + UniformDirtyChunksPerWord - 1) / UniformDirtyChunksPerWord);

        bool bInRun = false;
        uint64_t RunStart = 0;
        uint64_t RunEnd = 0;
        const auto FlushRun = [&]() -> bool
        {
            if (!bInRun)
                return true;
            bInRun = false;
            return Visit(RunStart, RunEnd - RunStart);
        };

        for (size_t WordIndex = FirstWord; WordIndex < LastWord && WordIndex < Bits.size(); ++WordIndex)
        {
            uint64_t Word = Bits[WordIndex];
            if (Word == 0)
                continue;

            const uint64_t BaseChunk = static_cast<uint64_t>(WordIndex) * UniformDirtyChunksPerWord;
            const uint64_t LowChunk = FirstChunk > BaseChunk ? FirstChunk - BaseChunk : 0;
            const uint64_t HighChunk = LastChunkExclusive > BaseChunk
                ? std::min<uint64_t>(UniformDirtyChunksPerWord, LastChunkExclusive - BaseChunk)
                : 0;
            if (LowChunk >= HighChunk)
                continue;

            uint64_t Mask = ~uint64_t{0} << LowChunk;
            if (HighChunk < UniformDirtyChunksPerWord)
                Mask &= (uint64_t{1} << HighChunk) - 1;
            Word &= Mask;

            while (Word != 0)
            {
                const unsigned Bit = static_cast<unsigned>(std::countr_zero(Word));
                Word &= Word - 1;
                const uint64_t Chunk = BaseChunk + static_cast<uint64_t>(Bit);
                const uint64_t ChunkStart = std::max(ByteStart, Chunk * UniformDirtyChunkSize);
                const uint64_t ChunkEnd =
                    std::min(ByteEnd, (Chunk + 1) * UniformDirtyChunkSize);
                if (ChunkEnd <= ChunkStart)
                    continue;

                if (bInRun && ChunkStart <= RunEnd)
                {
                    RunEnd = std::max(RunEnd, ChunkEnd);
                }
                else
                {
                    if (!FlushRun())
                        return false;
                    bInRun = true;
                    RunStart = ChunkStart;
                    RunEnd = ChunkEnd;
                }
            }
        }
        return FlushRun();
    }
    ERHIFormat ToRHIFormat(EPixelFormat Format)
    {
        switch (Format)
        {
        case EPixelFormat::BGRA8: return ERHIFormat::BGRA8Unorm;
        case EPixelFormat::RGBA8: return ERHIFormat::RGBA8Unorm;
        case EPixelFormat::RGBA8Srgb: return ERHIFormat::RGBA8Srgb;
        case EPixelFormat::RGBA16Float: return ERHIFormat::RGBA16Float;
        case EPixelFormat::RGBA32Float: return ERHIFormat::RGBA32Float;
        case EPixelFormat::D24S8: return ERHIFormat::D24S8;
        case EPixelFormat::D32Float: return ERHIFormat::D32Float;
        default: return ERHIFormat::Unknown;
        }
    }

    EPixelFormat ToPixelFormat(ERHIFormat Format)
    {
        switch (Format)
        {
        case ERHIFormat::D24S8: return EPixelFormat::D24S8;
        case ERHIFormat::D32Float: return EPixelFormat::D32Float;
        default: return EPixelFormat::Unknown;
        }
    }

    // Format queries establish whether a format can be used as a single-sample
    // depth attachment. They are not authoritative for combined depth + sampled
    // usage on every API; that combination is validated by actually creating
    // the requested texture and view through the RHI.
    bool IsUsableDepthFormat(IRHIDevice& Device, ERHIFormat Format)
    {
        const FRHIFormatCapabilities Caps = Device.GetFormatCapabilities(Format);
        return Caps.bIsKnown && Caps.bDepthStencil
            && (Caps.SupportedSampleCounts & (1u << 1)) != 0;
    }

    uint32_t VertexLocation(ERenderVertexElement Element)
    {
        switch (Element)
        {
        case ERenderVertexElement::Position: return 0;
        case ERenderVertexElement::Normal: return 1;
        case ERenderVertexElement::Tangent: return 2;
        case ERenderVertexElement::Bitangent: return 3;
        case ERenderVertexElement::TexCoord0: return 4;
        case ERenderVertexElement::TexCoord1: return 5;
        case ERenderVertexElement::Color0: return 6;
        case ERenderVertexElement::BlendIndices: return 7;
        case ERenderVertexElement::BlendWeights: return 8;
        default: return 0;
        }
    }
}

FRenderPass::FRenderPass(IRHIDevice& InDevice, FRenderTargetResource& InTarget, const char* InDebugName)
    : Device(&InDevice), Target(&InTarget), DebugName(InDebugName)
{
    const FRHIDeviceCapabilities Capabilities = Device->GetCapabilities();
    ConstantBufferOffsetAlignment = std::max<uint64_t>(
        1, Capabilities.ConstantBufferOffsetAlignment);
    MaxBufferSize = Capabilities.MaxBufferSize;
    Queue = Device->GetCommandQueue(ERHICommandQueueType::Graphics);
    for (uint32_t Index = 0; Index < FrameResourceCount; ++Index)
    {
        FFrameResources& Frame = FrameResources.Emplace();
        Frame.Allocator = Device->CreateCommandAllocator(ERHICommandQueueType::Graphics);
        if (Frame.Allocator.IsValid())
            Frame.CommandList = Device->CreateCommandList(ERHICommandQueueType::Graphics, *Frame.Allocator);
        Frame.Fence = Device->CreateFence();
    }
}
bool FRenderPass::IsValid() const
{
    if (!Device || !Queue || FrameResources.Num() != static_cast<int32_t>(FrameResourceCount))
        return false;
    for (const FFrameResources& Frame : FrameResources)
        if (!Frame.Allocator.IsValid() || !Frame.CommandList.IsValid() || !Frame.Fence.IsValid())
            return false;
    return true;
}
FRenderPass::~FRenderPass()
{
    if (bRecording)
        End();

    bool bFenceWaitFailed = false;
    for (FFrameResources& Frame : FrameResources)
    {
        if (Frame.Fence.IsValid() && Frame.FenceValue
            && !RHIIsSuccess(Frame.Fence->Wait(Frame.FenceValue, UINT64_MAX)))
        {
            bFenceWaitFailed = true;
        }
    }

    // Waiting on the device is an exceptional fallback only. Normal pass
    // destruction is protected by its per-frame fence values.
    if (bFenceWaitFailed && Device)
        Device->WaitIdle();
}
void FRenderPass::SetClearColor(const FLinearColor& Color)
{
    ClearColor = FRHIColor(Color.R, Color.G, Color.B, Color.A);
}
void FRenderPass::Clear()
{
    // Render-pass load operations perform the clear before drawing begins.
}

bool FRenderPass::SetScissor(const FIntRect& Rect)
{
    if (!bRecording || !Target || Rect.Width() < 0 || Rect.Height() < 0)
        return false;

    const FIntRect TargetRect = Target->GetRect();
    FIntRect Clipped;
    Clipped.Min.X = std::clamp(Rect.Min.X, TargetRect.Min.X, TargetRect.Max.X);
    Clipped.Min.Y = std::clamp(Rect.Min.Y, TargetRect.Min.Y, TargetRect.Max.Y);
    Clipped.Max.X = std::clamp(Rect.Max.X, TargetRect.Min.X, TargetRect.Max.X);
    Clipped.Max.Y = std::clamp(Rect.Max.Y, TargetRect.Min.Y, TargetRect.Max.Y);

    // Empty scissors are meaningful: they suppress rasterization until the
    // next clip region is applied.
    if (Clipped.Max.X < Clipped.Min.X)
        Clipped.Max.X = Clipped.Min.X;
    if (Clipped.Max.Y < Clipped.Min.Y)
        Clipped.Max.Y = Clipped.Min.Y;

    return GetActiveFrameResources().CommandList->SetScissor(FRHIRect(
        Clipped.Min.X,
        Clipped.Min.Y,
        static_cast<uint32_t>(Clipped.Width()),
        static_cast<uint32_t>(Clipped.Height())));
}
bool FRenderPass::CreateFramebufferForPass()
{
    if (!Target || !Device)
        return false;
    FFrameResources& Frame = GetActiveFrameResources();
    Frame.ActiveFramebuffer = nullptr;
    if (!Target->IsWindowTarget())
    {
        Frame.ActiveFramebuffer = Target->Framebuffer.Get();
        return Target->Framebuffer.IsValid();
    }

    AcquiredColorImage = Target->AcquireColorAttachment(*this);
    if (!AcquiredColorImage)
        return false;

    Frame.ActiveFramebuffer = Target->FindOrCreateWindowFramebuffer(
        AcquiredColorImage, Target->AcquiredImageIndex, DebugName);
    return Frame.ActiveFramebuffer && Frame.ActiveFramebuffer->IsValid();
}
bool FRenderPass::Begin(
    FRenderTargetResource& InTarget,
    const FIntRect& Viewport,
    bool bClear,
    bool bInGraphManagedDepthTransitions)
{
    if (!IsValid())
        return false;
    if (InTarget.IsWindowTarget() && !InTarget.bFrameActive)
        return false;
    if (bRecording && !End())
        return false;

    bCapturePerformance = (++PerformanceDiagnosticFrame % 120u) == 1u;
    PerformancePassStartSeconds = bCapturePerformance ? FPlatformTime::Seconds() : 0.0;
    PerformanceFenceWaitMilliseconds = 0.0;
    PerformanceBindingCacheResetMilliseconds = 0.0;
    PerformanceFramebufferCreateMilliseconds = 0.0;
    PerformanceBindingSetCreateMilliseconds = 0.0;
    PerformanceQueueSubmitMilliseconds = 0.0;
    PerformancePresentMilliseconds = 0.0;
    PerformanceBindingSetCreateCount = 0;

    ActiveFrameIndex = NextFrameIndex;
    NextFrameIndex = (NextFrameIndex + 1) % FrameResourceCount;
    FFrameResources& Frame = GetActiveFrameResources();
    const double FenceWaitStartSeconds = bCapturePerformance ? FPlatformTime::Seconds() : 0.0;
    const bool bFrameFenceReady = !Frame.FenceValue
        || RHIIsSuccess(Frame.Fence->Wait(Frame.FenceValue, UINT64_MAX));
    if (bCapturePerformance)
        PerformanceFenceWaitMilliseconds =
            (FPlatformTime::Seconds() - FenceWaitStartSeconds) * 1000.0;
    if (!bFrameFenceReady)
        return false;

    const double BindingCacheResetStartSeconds =
        bCapturePerformance ? FPlatformTime::Seconds() : 0.0;
    // Binding sets backed by persistent per-slot uniform upload buffers remain
    // valid after this slot's fence completes. Keep entries whose shared program
    // owner is retained; borrowed-reference program entries are frame-local.
    for (int32_t CacheIndex = Frame.ProgramBindingCaches.Num() - 1;
        CacheIndex >= 0;
        --CacheIndex)
    {
        const FFrameResources::FProgramBindingCache& Cache =
            Frame.ProgramBindingCaches[CacheIndex];
        if (!Cache.ProgramOwner.IsValid()
            || Cache.ProgramOwner->GetResourceGeneration() != Cache.ResourceGeneration)
        {
            Frame.ProgramBindingCaches.RemoveAtSwap(CacheIndex);
        }
    }

    // Capacity pruning is also deferred until this slot's fence has completed.
    // A binding set referenced by commands recorded in the previous use of the
    // slot must never be destroyed while that command list is still in flight.
    constexpr int32_t MaxPersistentProgramBindingCaches = 128;
    while (Frame.ProgramBindingCaches.Num() > MaxPersistentProgramBindingCaches)
        Frame.ProgramBindingCaches.RemoveAtSwap(Frame.ProgramBindingCaches.Num() - 1);

    if (bCapturePerformance)
        PerformanceBindingCacheResetMilliseconds =
            (FPlatformTime::Seconds() - BindingCacheResetStartSeconds) * 1000.0;
    Frame.ActiveUniformSlices.Empty();
    ResetUniformShadow();
    for (FFrameResources::FUniformUploadBlock& Block : Frame.UniformUploadBlocks)
    {
        // The frame fence has completed before this slot is reset. End any
        // leftover mapping defensively before the upload block is reused.
        if (Block.bUpdateBatchActive)
        {
            if (Block.Buffer.IsValid())
                Block.Buffer->EndUpdateBatch();
            Block.bUpdateBatchActive = false;
        }
        // Re-zero the ranges written last time this slot was used so the next
        // slice allocation can assume every untouched byte is already zero.
        if (Block.bHasDirtyData)
        {
            if (!Block.Buffer.IsValid() || !Block.Buffer->IsValid())
                return false;
            bool bCleared = true;
            VisitUniformDirtyRanges(Block.DirtyChunks, 0, Block.Capacity,
                [&](uint64_t RunStart, uint64_t RunSize) -> bool
                {
                    if (RunSize > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
                    {
                        bCleared = false;
                        return false;
                    }
                    if (ScratchZeroBytes.size() < static_cast<size_t>(RunSize))
                        ScratchZeroBytes.assign(static_cast<size_t>(RunSize), uint8_t{0});
                    if (!Block.bUpdateBatchActive)
                    {
                        if (!Block.Buffer->BeginUpdateBatch())
                        {
                            bCleared = false;
                            return false;
                        }
                        Block.bUpdateBatchActive = true;
                    }
                    if (!Block.Buffer->Update(RunStart, ScratchZeroBytes.data(), RunSize))
                    {
                        bCleared = false;
                        return false;
                    }
                    return true;
                });
            if (!bCleared)
                return false;
            ClearUniformDirtyBits(Block.DirtyChunks);
            Block.bHasDirtyData = false;
        }
        Block.Offset = 0;
    }
    Frame.ActiveUniformUploadBlockIndex = 0;
    Frame.RetainedVertexBuffers.Empty();
    Frame.RetainedIndexBuffers.Empty();
    Frame.RetainedStorageBuffers.Empty();
    Frame.RetainedComputePasses.Empty();
    Frame.RetainedTextures.Empty();
    PendingComputeWaits.Empty();

    // Validate and retain indirect argument buffers before recording any
    // barriers. Reference overloads remain borrowed through this frame fence.
    for (const FPendingIndirectBuffer& Pending : PendingIndirectBuffers)
    {
        if (!Pending.Buffer || !Pending.Buffer->IsValid()
            || !Pending.Buffer->Desc.bIndirectArguments
            || Pending.Buffer->OwnerDevice != InTarget.RenderDevice)
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Invalid or cross-device indirect argument buffer prepared for pass '{}'.",
                DebugName ? DebugName : "<unnamed>");
            return false;
        }

        if (Pending.Owner.IsValid())
        {
            bool bAlreadyRetained = false;
            for (const TSharedPtr<FStorageBuffer>& Retained : Frame.RetainedStorageBuffers)
                if (Retained.Get() == Pending.Owner.Get())
                {
                    bAlreadyRetained = true;
                    break;
                }
            if (!bAlreadyRetained)
                Frame.RetainedStorageBuffers.Add(Pending.Owner);
        }
    }
    Frame.RetainedPrograms.Empty();
    Frame.ActiveFramebuffer = nullptr;
    if (!Frame.Allocator->Reset())
        return false;

    Target = &InTarget;
    bGraphManagedDepthTransitions = bInGraphManagedDepthTransitions;
    bWindowPass = Target->IsWindowTarget();
    const double FramebufferCreateStartSeconds =
        bCapturePerformance ? FPlatformTime::Seconds() : 0.0;
    const bool bFramebufferReady = CreateFramebufferForPass();
    if (bCapturePerformance)
        PerformanceFramebufferCreateMilliseconds =
            (FPlatformTime::Seconds() - FramebufferCreateStartSeconds) * 1000.0;
    if (!bFramebufferReady || !Frame.CommandList->Begin())
        return false;
    bHasActiveFrame = true;

    TArray<FRHIResourceBarrierDesc>& BeginBarriers = Frame.BeginBarriers;
    BeginBarriers.Empty();
    FRHIResourceBarrierDesc ColorBegin;
    ColorBegin.Resource = bWindowPass ? static_cast<IRHIResource*>(AcquiredColorImage)
        : static_cast<IRHIResource*>(Target->ColorTexture.GetRHITextureView());
    ColorBegin.Before = bWindowPass ? Target->AcquiredColorState : Target->ColorState;
    ColorBegin.After = ERHIResourceState::RenderTarget;
    if (ColorBegin.Resource && ColorBegin.Before != ColorBegin.After)
        BeginBarriers.Add(ColorBegin);

    if (!bWindowPass)
    {
        for (int32_t Index = 0; Index < Target->AdditionalColorTextures.Num(); ++Index)
        {
            FTexture* Attachment = Target->AdditionalColorTextures[Index].Get();
            if (!Attachment || !Attachment->GetRHITextureView())
            {
                Frame.CommandList->End();
                bHasActiveFrame = false;
                return false;
            }
            FRHIResourceBarrierDesc AdditionalColorBegin;
            AdditionalColorBegin.Resource = Attachment->GetRHITextureView();
            AdditionalColorBegin.Before = Target->AdditionalColorStates[Index];
            AdditionalColorBegin.After = ERHIResourceState::RenderTarget;
            if (AdditionalColorBegin.Before != AdditionalColorBegin.After)
                BeginBarriers.Add(AdditionalColorBegin);
        }
    }

    if (!bGraphManagedDepthTransitions)
    {
        if (IRHITextureView* DepthView = Target->DepthTexture.GetRHITextureView())
        {
            FRHIResourceBarrierDesc DepthBegin;
            DepthBegin.Resource = DepthView;
            DepthBegin.Before = Target->DepthState;
            DepthBegin.After = ERHIResourceState::DepthWrite;
            if (DepthBegin.Before != DepthBegin.After)
                BeginBarriers.Add(DepthBegin);
        }
    }

    // Graph-declared resources transition before entering the native render pass.
    for (const FRHIResourceBarrierDesc& GraphBarrier : PendingGraphBarriers)
        BeginBarriers.Add(GraphBarrier);

    // Compute-produced indexed draw arguments become consumable only after
    // the compute timeline wait (added at Submit) and this UAV->INDIRECT barrier.
    for (const FPendingIndirectBuffer& Pending : PendingIndirectBuffers)
    {
        FStorageBuffer& Buffer = *Pending.Buffer;
        if (Buffer.CurrentState == ERHIResourceState::IndirectArgument)
            continue;

        FRHIResourceBarrierDesc IndirectBegin;
        IndirectBegin.Resource = Buffer.Resource.Get();
        IndirectBegin.Before = Buffer.CurrentState;
        IndirectBegin.After = ERHIResourceState::IndirectArgument;
        BeginBarriers.Add(IndirectBegin);
    }

    if (!BeginBarriers.IsEmpty()
        && !Frame.CommandList->ResourceBarrier(BeginBarriers.GetData(), static_cast<uint32_t>(BeginBarriers.Num())))
    {
        Frame.CommandList->End();
        bHasActiveFrame = false;
        return false;
    }
    PendingGraphBarriers.Empty();

    FRHIRenderPassDesc Desc;
    Desc.Framebuffer = Frame.ActiveFramebuffer;
    Desc.RenderArea = FRHIRect(Viewport.Min.X, Viewport.Min.Y,
        static_cast<uint32_t>(Viewport.Width()), static_cast<uint32_t>(Viewport.Height()));
    if (bWindowPass || Target->ColorTexture.GetRHITextureView())
    {
        FRHIColorAttachmentOps ColorOps;
        ColorOps.LoadOp = bClear ? ERHIAttachmentLoadOp::Clear : ERHIAttachmentLoadOp::Load;
        ColorOps.StoreOp = ERHIAttachmentStoreOp::Store;
        ColorOps.ClearValue = ClearColor;
        Desc.ColorAttachments.Add(ColorOps);
        if (!bWindowPass)
        {
            for (int32_t Index = 0; Index < Target->AdditionalColorTextures.Num(); ++Index)
                Desc.ColorAttachments.Add(ColorOps);
        }
    }
    Desc.DepthStencil.DepthLoadOp = bClear
        ? ERHIAttachmentLoadOp::Clear
        : ERHIAttachmentLoadOp::Load;
    Desc.DepthStencil.DepthStoreOp = ERHIAttachmentStoreOp::Store;
    Desc.DepthStencil.ClearDepth = 1.0f;
    Desc.DebugName = DebugName;
    if (!Frame.CommandList->BeginRenderPass(Desc))
    {
        Frame.CommandList->End();
        bHasActiveFrame = false;
        return false;
    }

    FRHIViewport RHIViewport;
    RHIViewport.X = static_cast<float>(Viewport.Min.X);
    RHIViewport.Y = static_cast<float>(Viewport.Min.Y);
    RHIViewport.Width = static_cast<float>(Viewport.Width());
    RHIViewport.Height = static_cast<float>(Viewport.Height());
    const FRHIRect Scissor(Viewport.Min.X, Viewport.Min.Y,
        static_cast<uint32_t>(Viewport.Width()), static_cast<uint32_t>(Viewport.Height()));
    if (!Frame.CommandList->SetViewport(RHIViewport)
        || !Frame.CommandList->SetScissor(Scissor))
    {
        Frame.CommandList->EndRenderPass();
        Frame.CommandList->End();
        bHasActiveFrame = false;
        return false;
    }

    bRecording = true;
    CurrentProgram = nullptr;
    CurrentBoundTextureSlots.Empty();
    CurrentVertexBuffer = nullptr;
    CurrentVertexBufferGeneration = 0;
    CurrentIndexBuffer = nullptr;
    CurrentIndexBufferGeneration = 0;
    CurrentPipeline = nullptr;
    BoundPipelineProgram = nullptr;
    BoundPipelineProgramGeneration = 0;
    bHasBoundPipeline = false;
    return true;
}
void FRenderPass::SetPipelineState(const FRHIPipelineState& State)
{
    PipelineState = State;
}
void FRenderPass::SetPipelineState(const FRenderPipelineState& State)
{
    SetPipelineState(RenderCoreStateConversion::ToRHI(State));
}
bool FRenderPass::PipelineStateEquals(const FRHIPipelineState& A, const FRHIPipelineState& B) const
{
    if (A.CullMode != B.CullMode
        || A.DepthCompare != B.DepthCompare
        || A.bDepthTest != B.bDepthTest
        || A.bDepthWrite != B.bDepthWrite
        || A.bBlendEnabled != B.bBlendEnabled
        || A.FrontFace != B.FrontFace
        || A.PolygonMode != B.PolygonMode
        || A.bDepthClampEnabled != B.bDepthClampEnabled
        || A.bDepthBiasEnabled != B.bDepthBiasEnabled
        || A.DepthBiasConstant != B.DepthBiasConstant
        || A.DepthBiasSlope != B.DepthBiasSlope
        || A.DepthBiasClamp != B.DepthBiasClamp
        || A.bStencilTest != B.bStencilTest
        || A.StencilReadMask != B.StencilReadMask
        || A.StencilWriteMask != B.StencilWriteMask
        || A.FrontStencil.Compare != B.FrontStencil.Compare
        || A.FrontStencil.StencilFail != B.FrontStencil.StencilFail
        || A.FrontStencil.DepthFail != B.FrontStencil.DepthFail
        || A.FrontStencil.Pass != B.FrontStencil.Pass
        || A.BackStencil.Compare != B.BackStencil.Compare
        || A.BackStencil.StencilFail != B.BackStencil.StencilFail
        || A.BackStencil.DepthFail != B.BackStencil.DepthFail
        || A.BackStencil.Pass != B.BackStencil.Pass
        || A.bAlphaToCoverage != B.bAlphaToCoverage
        || A.SampleCount != B.SampleCount
        || A.ColorBlendStates.Num() != B.ColorBlendStates.Num())
    {
        return false;
    }

    for (int32_t Index = 0; Index < A.ColorBlendStates.Num(); ++Index)
    {
        const FRHIBlendAttachmentState& Left = A.ColorBlendStates[Index];
        const FRHIBlendAttachmentState& Right = B.ColorBlendStates[Index];
        if (Left.bEnabled != Right.bEnabled
            || Left.SourceColor != Right.SourceColor
            || Left.DestinationColor != Right.DestinationColor
            || Left.ColorOperation != Right.ColorOperation
            || Left.SourceAlpha != Right.SourceAlpha
            || Left.DestinationAlpha != Right.DestinationAlpha
            || Left.AlphaOperation != Right.AlphaOperation
            || Left.WriteMask != Right.WriteMask)
        {
            return false;
        }
    }
    return true;
}

bool FRenderPass::VertexLayoutEquals(const FRHIVertexLayout& A, const FRHIVertexLayout& B) const
{
    if (A.Stride != B.Stride || A.AttributeCount != B.AttributeCount)
        return false;
    for (uint32_t Index = 0; Index < A.AttributeCount; ++Index)
    {
        if (A.Attributes[Index].Element != B.Attributes[Index].Element
            || A.Attributes[Index].Format != B.Attributes[Index].Format
            || A.Attributes[Index].Offset != B.Attributes[Index].Offset)
        {
            return false;
        }
    }
    return true;
}

void FRenderPass::ResetUniformShadow()
{
    // Retain storage between draws but invalidate the active logical layout.
    ActiveUniformShadowOffsets.clear();
    ActiveUniformShadowSizes.clear();
    ActiveUniformShadowProgram = nullptr;
    bUniformSliceNeedsUpload = false;
}

bool FRenderPass::BindVertexBuffer(FVertexBuffer& Buffer)
{
    if (!bRecording || !Buffer.IsValid())
        return false;

    const uint64_t Generation = Buffer.GetGeneration();
    if (CurrentVertexBuffer == &Buffer && CurrentVertexBufferGeneration == Generation)
        return true;

    FRHIBufferView View = Buffer.GetView();
    if (!GetActiveFrameResources().CommandList->SetVertexBuffers(0, &View, 1))
    {
        CurrentVertexBuffer = nullptr;
        CurrentVertexBufferGeneration = 0;
        return false;
    }
    CurrentVertexBuffer = &Buffer;
    CurrentVertexBufferGeneration = Generation;
    return true;
}
bool FRenderPass::BindProgram(FShaderProgram& Program)
{
    return BindProgram(Program, TArray<uint32_t>());
}

bool FRenderPass::BindProgram(
    FShaderProgram& Program,
    const TArray<uint32_t>& UniformBufferSizes)
{
    if (!bRecording)
        return false;

    const bool bHasVertexBuffer =
        CurrentVertexBuffer && CurrentVertexBuffer->IsValid();
    FRHIVertexLayout NativeLayout;
    if (bHasVertexBuffer)
        NativeLayout = RenderCoreStateConversion::ToRHI(CurrentVertexBuffer->GetDesc().Layout);

    // Rebinding the same program with an unchanged pipeline state and vertex
    // layout does not need another pipeline lookup or RHI bind. A fresh uniform
    // slice is still allocated below so caller-visible uniform semantics stay
    // identical to a newly bound program.
    const uint64_t ProgramGeneration = Program.GetResourceGeneration();
    const bool bReusePipeline =
        CurrentPipeline && bHasBoundPipeline
        && BoundPipelineProgram == &Program
        && BoundPipelineProgramGeneration == ProgramGeneration
        && PipelineStateEquals(BoundPipelineState, PipelineState)
        && VertexLayoutEquals(BoundPipelineLayout, NativeLayout);
    IRHIGraphicsPipeline* ReusedPipeline = bReusePipeline ? CurrentPipeline : nullptr;

    CurrentProgram = nullptr;
    CurrentPipeline = nullptr;
    CurrentBoundTextureSlots.Empty();
    ResetUniformShadow();
    GetActiveFrameResources().ActiveUniformSlices.Empty();
    if (Program.IsCompute() || !Program.IsValid() || !bHasVertexBuffer)
    {
        BoundPipelineProgram = nullptr;
        BoundPipelineProgramGeneration = 0;
        bHasBoundPipeline = false;
        return false;
    }

    if (ReusedPipeline)
    {
        CurrentPipeline = ReusedPipeline;
    }
    else
    {
        // Shared programs are weakly referenced by the pipeline cache. Their frame
        // owner is released only after its fence, so expired entries can be pruned
        // without retaining obsolete shader programs for the pass lifetime.
        for (int32_t Index = PipelineCache.Num() - 1; Index >= 0; --Index)
        {
            const FGraphicsPipelineCacheEntry& Entry = PipelineCache[Index];
            if (Entry.bHasProgramOwner && !Entry.ProgramOwner.IsValid())
                PipelineCache.RemoveAt(Index);
        }

        const FRenderVertexLayout& Layout = CurrentVertexBuffer->GetDesc().Layout;
        FGraphicsPipelineCacheEntry* CacheEntry = nullptr;
        for (FGraphicsPipelineCacheEntry& Entry : PipelineCache)
        {
            if (Entry.Program == &Program
                && Entry.VertexShader == Program.VertexShader.Get()
                && Entry.FragmentShader == Program.FragmentShader.Get()
                && PipelineStateEquals(Entry.State, PipelineState)
                && VertexLayoutEquals(Entry.VertexLayout, NativeLayout))
            {
                CacheEntry = &Entry;
                break;
            }
        }

        if (!CacheEntry)
        {
            FRHIGraphicsPipelineDesc Desc;
            Desc.VertexShader = Program.VertexShader.Get();
            Desc.FragmentShader = Program.FragmentShader.Get();
            for (const TUniquePtr<IRHIResourceLayout>& ResourceLayout : Program.ResourceLayouts)
                Desc.ResourceLayouts.Add(ResourceLayout.Get());
            Desc.Topology = ERHIPrimitiveTopology::TriangleList;
            Desc.State = PipelineState;
            for (uint32_t Attachment = 0;
                Attachment < Target->GetNumColorAttachments(); ++Attachment)
            {
                const ERHIFormat Format = Target->GetColorFormat(Attachment);
                if (Format != ERHIFormat::Unknown)
                    Desc.ColorFormats.Add(Format);
            }
            Desc.DepthStencilFormat = Target->GetDepthFormat();
            Desc.DebugName = DebugName ? DebugName : "RenderCoreGraphicsPipeline";

            FRHIVertexStreamDesc Stream;
            Stream.Binding = 0;
            Stream.Stride = Layout.Stride;
            Desc.VertexStreams.Add(Stream);
            const bool bUseReflectedInputs = !Program.GetVertexInputs().IsEmpty();
            for (uint32_t Index = 0; Index < Layout.AttributeCount; ++Index)
            {
                const FRenderVertexAttribute& Source = Layout.Attributes[Index];
                const FShaderVertexInput* Reflected = Program.FindVertexInput(Source.Element);
                if (bUseReflectedInputs && !Reflected)
                    continue; // Not consumed by the compiled vertex shader.

                FRHIVertexAttributeDesc Attribute;
                Attribute.Element = RenderCoreStateConversion::ToRHI(Source.Element);
                Attribute.Location = Reflected ? Reflected->Location : VertexLocation(Source.Element);
                Attribute.Binding = 0;
                Attribute.Format = RenderCoreStateConversion::ToRHI(Source.Format);
                Attribute.Offset = Source.Offset;
                Desc.VertexAttributes.Add(Attribute);
            }

            TUniquePtr<IRHIGraphicsPipeline> NewPipeline = Device->CreateGraphicsPipeline(Desc);
            if (!NewPipeline.IsValid() || !NewPipeline->IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore] Failed to create graphics pipeline '{}' (attributes={}).",
                    Desc.DebugName, Desc.VertexAttributes.Num());
                BoundPipelineProgram = nullptr;
                BoundPipelineProgramGeneration = 0;
                bHasBoundPipeline = false;
                return false;
            }

            CacheEntry = &PipelineCache.Emplace();
            CacheEntry->Program = &Program;
            CacheEntry->VertexShader = Program.VertexShader.Get();
            CacheEntry->FragmentShader = Program.FragmentShader.Get();
            CacheEntry->State = PipelineState;
            CacheEntry->VertexLayout = NativeLayout;
            CacheEntry->Pipeline = TUniquePtr<IRHIGraphicsPipeline>(NewPipeline.Release());
        }

        CurrentPipeline = CacheEntry->Pipeline.Get();
        if (!CurrentPipeline
            || !GetActiveFrameResources().CommandList->SetGraphicsPipeline(*CurrentPipeline))
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Failed to bind graphics pipeline for '{}'.",
                Program.GetParameters().IsEmpty() ? "<unknown>" : Program.GetParameters()[0].Name.CStr());
            CurrentPipeline = nullptr;
            BoundPipelineProgram = nullptr;
            BoundPipelineProgramGeneration = 0;
            bHasBoundPipeline = false;
            return false;
        }
        BoundPipelineProgram = &Program;
        BoundPipelineProgramGeneration = ProgramGeneration;
        BoundPipelineState = PipelineState;
        BoundPipelineLayout = NativeLayout;
        bHasBoundPipeline = true;
    }

    CurrentProgram = &Program;
    CurrentBoundTextureSlots.Empty();
    if (!AllocateUniformSlices(Program, false, &UniformBufferSizes))
    {
        CurrentProgram = nullptr;
        CurrentPipeline = nullptr;
        BoundPipelineProgram = nullptr;
        BoundPipelineProgramGeneration = 0;
        bHasBoundPipeline = false;
        return false;
    }
    return true;
}
bool FRenderPass::BindProgram(const TSharedPtr<FShaderProgram>& Program)
{
    return BindProgram(Program, TArray<uint32_t>());
}

bool FRenderPass::BindProgram(
    const TSharedPtr<FShaderProgram>& Program,
    const TArray<uint32_t>& UniformBufferSizes)
{
    if (!bRecording)
        return false;
    if (!Program.IsValid())
    {
        CurrentProgram = nullptr;
        CurrentPipeline = nullptr;
        BoundPipelineProgram = nullptr;
        BoundPipelineProgramGeneration = 0;
        bHasBoundPipeline = false;
        CurrentBoundTextureSlots.Empty();
        ResetUniformShadow();
        if (bHasActiveFrame)
            GetActiveFrameResources().ActiveUniformSlices.Empty();
        return false;
    }

    const bool bBound = BindProgram(*Program, UniformBufferSizes);
    if (bBound && CurrentProgram == Program.Get())
        RetainProgram(Program);
    return bBound;
}

void FRenderPass::RetainProgram(const TSharedPtr<FShaderProgram>& Program)
{
    if (!bRecording || !Program.IsValid())
        return;

    for (FGraphicsPipelineCacheEntry& Entry : PipelineCache)
    {
        if (Entry.Program != Program.Get())
            continue;
        Entry.ProgramOwner = TWeakPtr<FShaderProgram>(Program);
        Entry.bHasProgramOwner = true;
    }

    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FShaderProgram>& Retained : Frame.RetainedPrograms)
        if (Retained.Get() == Program.Get())
            return;
    Frame.RetainedPrograms.Add(Program);
}

bool FRenderPass::BindIndexBuffer(FIndexBuffer& Buffer)
{
    if (!bRecording || !Buffer.IsValid())
        return false;

    const uint64_t Generation = Buffer.GetGeneration();
    if (CurrentIndexBuffer == &Buffer && CurrentIndexBufferGeneration == Generation)
        return true;

    if (!GetActiveFrameResources().CommandList->SetIndexBuffer(Buffer.GetView(),
            Buffer.GetDesc().b32BitIndices ? ERHIIndexFormat::UInt32 : ERHIIndexFormat::UInt16))
    {
        CurrentIndexBuffer = nullptr;
        CurrentIndexBufferGeneration = 0;
        return false;
    }
    CurrentIndexBuffer = &Buffer;
    CurrentIndexBufferGeneration = Generation;
    return true;
}

bool FRenderPass::BindVertexBuffer(const TSharedPtr<FVertexBuffer>& Buffer)
{
    if (!Buffer.IsValid() || !Buffer->IsValid() || !bRecording)
        return false;
    if (!BindVertexBuffer(*Buffer))
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FVertexBuffer>& Retained : Frame.RetainedVertexBuffers)
        if (Retained.Get() == Buffer.Get())
            return true;
    Frame.RetainedVertexBuffers.Add(Buffer);
    return true;
}

bool FRenderPass::BindIndexBuffer(const TSharedPtr<FIndexBuffer>& Buffer)
{
    if (!Buffer.IsValid() || !Buffer->IsValid() || !bRecording)
        return false;
    if (!BindIndexBuffer(*Buffer))
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FIndexBuffer>& Retained : Frame.RetainedIndexBuffers)
        if (Retained.Get() == Buffer.Get())
            return true;
    Frame.RetainedIndexBuffers.Add(Buffer);
    return true;
}

bool FRenderPass::PrepareResourceBarrier(
    IRHIResource& Resource,
    ERHIResourceState Before,
    ERHIResourceState After)
{
    FRHIResourceBarrierDesc Barrier;
    Barrier.Resource = &Resource;
    Barrier.Before = Before;
    Barrier.After = After;
    TArray<FRHIResourceBarrierDesc> Barriers;
    Barriers.Add(Barrier);
    return PrepareResourceBarriers(Barriers);
}

bool FRenderPass::PrepareResourceBarriers(
    const TArray<FRHIResourceBarrierDesc>& Barriers)
{
    if (bRecording)
        return false;

    // Validate the complete batch, including conflicts with previously queued
    // barriers, before mutating PendingGraphBarriers.
    for (int32_t Index = 0; Index < Barriers.Num(); ++Index)
    {
        const FRHIResourceBarrierDesc& Barrier = Barriers[Index];
        if (!Barrier.Resource || !Barrier.Resource->IsValid())
            return false;
        if (Barrier.Before == Barrier.After)
            continue;
        if (Barrier.After == ERHIResourceState::Undefined)
            return false;

        for (const FRHIResourceBarrierDesc& Existing : PendingGraphBarriers)
        {
            if (Existing.Resource == Barrier.Resource
                && (Existing.Before != Barrier.Before || Existing.After != Barrier.After))
                return false;
        }
        for (int32_t Previous = 0; Previous < Index; ++Previous)
        {
            const FRHIResourceBarrierDesc& Existing = Barriers[Previous];
            if (Existing.Resource == Barrier.Resource
                && (Existing.Before != Barrier.Before || Existing.After != Barrier.After))
                return false;
        }
    }

    // Append only one transition per resource. Identical entries are idempotent.
    for (const FRHIResourceBarrierDesc& Barrier : Barriers)
    {
        if (Barrier.Before == Barrier.After)
            continue;

        bool bAlreadyQueued = false;
        for (const FRHIResourceBarrierDesc& Existing : PendingGraphBarriers)
        {
            if (Existing.Resource == Barrier.Resource)
            {
                bAlreadyQueued = true;
                break;
            }
        }
        if (!bAlreadyQueued)
            PendingGraphBarriers.Add(Barrier);
    }
    return true;
}

void FRenderPass::DiscardPreparedResourceBarriers()
{
    if (!bRecording)
        PendingGraphBarriers.Empty();
}

bool FRenderPass::PrepareIndirectBuffer(FStorageBuffer& Buffer)
{
    if (!Buffer.IsValid() || !Buffer.Desc.bIndirectArguments
        || !Buffer.OwnerDevice || !Target
        || Target->RenderDevice != Buffer.OwnerDevice)
    {
        return false;
    }

    for (const FPendingIndirectBuffer& Pending : PendingIndirectBuffers)
        if (Pending.Buffer == &Buffer)
            return true;

    // Resource barriers must be emitted before BeginRenderPass. Register a new
    // indirect buffer before Begin(); Begin() records its transition in the
    // pre-render-pass barrier batch. A late request cannot be repaired in-place.
    if (bRecording && Buffer.CurrentState != ERHIResourceState::IndirectArgument)
        return false;

    FPendingIndirectBuffer& Pending = PendingIndirectBuffers.Emplace();
    Pending.Buffer = &Buffer;

    if (bRecording)
    {
        FFrameResources& Frame = GetActiveFrameResources();
        bool bAlreadyRetained = false;
        for (const TSharedPtr<FStorageBuffer>& Retained : Frame.RetainedStorageBuffers)
            if (Retained.Get() == &Buffer)
            {
                bAlreadyRetained = true;
                break;
            }
        // A reference overload is borrowed by contract; shared overloads below
        // install the owning handle before any draw command can use the resource.
        (void)bAlreadyRetained;
    }
    return true;
}

bool FRenderPass::PrepareIndirectBuffer(const TSharedPtr<FStorageBuffer>& Buffer)
{
    if (!Buffer.IsValid() || !PrepareIndirectBuffer(*Buffer))
        return false;

    for (FPendingIndirectBuffer& Pending : PendingIndirectBuffers)
        if (Pending.Buffer == Buffer.Get())
        {
            Pending.Owner = Buffer;
            if (bRecording)
            {
                FFrameResources& Frame = GetActiveFrameResources();
                bool bAlreadyRetained = false;
                for (const TSharedPtr<FStorageBuffer>& Retained : Frame.RetainedStorageBuffers)
                    if (Retained.Get() == Buffer.Get())
                    {
                        bAlreadyRetained = true;
                        break;
                    }
                if (!bAlreadyRetained)
                    Frame.RetainedStorageBuffers.Add(Buffer);
            }
            return true;
        }
    return false;
}

FRenderDevice* FRenderPass::GetRenderDevice() const
{
    return Target ? Target->GetRenderDevice() : nullptr;
}

bool FRenderPass::WaitForComputePass(const FComputePass& ComputePass)
{
    if (!bRecording || !ComputePass.IsValid()
        || !ComputePass.Fence.IsValid() || ComputePass.FenceValue == 0
        || !Target || Target->RenderDevice != ComputePass.RenderDevice)
    {
        return false;
    }

    if (Queue == ComputePass.Queue)
        return true;

    for (FRHIQueueFencePoint& Existing : PendingComputeWaits)
    {
        if (Existing.Fence != ComputePass.Fence.Get())
            continue;
        Existing.Value = std::max(Existing.Value, ComputePass.FenceValue);
        return true;
    }

    FRHIQueueFencePoint Wait;
    Wait.Fence = ComputePass.Fence.Get();
    Wait.Value = ComputePass.FenceValue;
    PendingComputeWaits.Add(Wait);
    return true;
}

bool FRenderPass::WaitForComputePass(
    const TSharedPtr<FComputePass>& ComputePass)
{
    if (!ComputePass.IsValid() || !WaitForComputePass(*ComputePass))
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FComputePass>& Retained : Frame.RetainedComputePasses)
        if (Retained.Get() == ComputePass.Get())
            return true;

    Frame.RetainedComputePasses.Add(ComputePass);
    return true;
}

bool FRenderPass::BindTexture(
    uint8_t Stage, const FShaderUniform& Sampler, const TSharedPtr<FTexture>& Texture)
{
    if (!Texture.IsValid() || !Texture->IsValid() || !bRecording)
        return false;
    if (!BindTexture(Stage, Sampler, *Texture))
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FTexture>& Retained : Frame.RetainedTextures)
        if (Retained.Get() == Texture.Get())
            return true;
    Frame.RetainedTextures.Add(Texture);
    return true;
}

bool FRenderPass::BeginDrawUniforms(bool bPreservePreviousValues)
{
    return BeginDrawUniforms(bPreservePreviousValues, TArray<uint32_t>());
}

bool FRenderPass::BeginDrawUniforms(
    bool bPreservePreviousValues,
    const TArray<uint32_t>& UniformBufferSizes)
{
    if (!bRecording || !CurrentProgram || !CurrentProgram->IsValid())
        return false;

    if (!AllocateUniformSlices(*CurrentProgram, bPreservePreviousValues,
            &UniformBufferSizes, nullptr))
    {
        CurrentProgram = nullptr;
        CurrentPipeline = nullptr;
        BoundPipelineProgram = nullptr;
        BoundPipelineProgramGeneration = 0;
        bHasBoundPipeline = false;
        CurrentBoundTextureSlots.Empty();
        ResetUniformShadow();
        GetActiveFrameResources().ActiveUniformSlices.Empty();
        return false;
    }
    return true;
}

bool FRenderPass::BeginDrawUniforms(
    bool bPreservePreviousValues,
    const TArray<uint32_t>& UniformBufferSizes,
    const TArray<uint8_t>& ChangedUniformBuffers)
{
    if (!bRecording || !CurrentProgram || !CurrentProgram->IsValid())
        return false;

    const TArray<uint8_t>* ChangeMask =
        ChangedUniformBuffers.IsEmpty() ? nullptr : &ChangedUniformBuffers;
    if (!AllocateUniformSlices(*CurrentProgram, bPreservePreviousValues,
            &UniformBufferSizes, ChangeMask))
    {
        CurrentProgram = nullptr;
        CurrentPipeline = nullptr;
        BoundPipelineProgram = nullptr;
        BoundPipelineProgramGeneration = 0;
        bHasBoundPipeline = false;
        CurrentBoundTextureSlots.Empty();
        ResetUniformShadow();
        GetActiveFrameResources().ActiveUniformSlices.Empty();
        return false;
    }
    return true;
}

bool FRenderPass::AllocateUniformSlices(
    FShaderProgram& Program,
    bool bPreservePreviousValues,
    const TArray<uint32_t>* RequestedUniformBufferSizes,
    const TArray<uint8_t>* ChangedUniformBuffers)
{
    FFrameResources& Frame = GetActiveFrameResources();
    if (!bPreservePreviousValues)
        Frame.ActiveUniformSlices.Empty();
    if (Program.UniformBuffers.IsEmpty())
    {
        Frame.ActiveUniformSlices.Empty();
        ResetUniformShadow();
        ActiveUniformShadowProgram = &Program;
        return true;
    }

    const uint64_t RHICBAlignment = ConstantBufferOffsetAlignment;
    const uint64_t Alignment = std::max<uint64_t>(
        RHICBAlignment, UniformDirtyChunkSize);
    const uint64_t BufferSizeLimit = MaxBufferSize;
    const uint64_t CapacityLimit = BufferSizeLimit != 0
        ? std::min(BufferSizeLimit, static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
        : static_cast<uint64_t>(std::numeric_limits<uint32_t>::max());

    const auto GetRequestedBufferSize = [RequestedUniformBufferSizes](
        int32_t BufferIndex, const FShaderProgram::FUniformBuffer& Buffer) -> uint64_t
    {
        if (RequestedUniformBufferSizes
            && BufferIndex >= 0
            && BufferIndex < RequestedUniformBufferSizes->Num()
            && (*RequestedUniformBufferSizes)[BufferIndex] != 0)
        {
            return (*RequestedUniformBufferSizes)[BufferIndex];
        }
        return Buffer.Size;
    };

    const auto BuildSlices = [&](uint64_t BaseOffset,
        uint64_t& OutEnd,
        TArray<FUniformBindingSlice>& OutSlices)
    {
        OutSlices.Empty();
        uint64_t Cursor = BaseOffset;
        for (int32_t BufferIndex = 0; BufferIndex < Program.UniformBuffers.Num(); ++BufferIndex)
        {
            const FShaderProgram::FUniformBuffer& Buffer = Program.UniformBuffers[BufferIndex];
            const uint64_t RequestedSize = GetRequestedBufferSize(BufferIndex, Buffer);
            if (RequestedSize == 0 || RequestedSize > Buffer.Size)
                return false;

            const uint64_t AllocationSize =
                ((RequestedSize + Alignment - 1) / Alignment) * Alignment;

            // Reuse an existing slice whenever the draw emitter confirms that
            // this particular constant buffer did not change. The previous
            // slice may reside in a different upload block from this draw's new slices.
            const bool bExplicitlyUnchanged =
                ChangedUniformBuffers
                && BufferIndex < ChangedUniformBuffers->Num()
                && (*ChangedUniformBuffers)[BufferIndex] == 0;
            const bool bLegacyPerViewReuse =
                !ChangedUniformBuffers && Buffer.bPerView;
            bool bReusedSlice = false;
            if (bPreservePreviousValues
                && ActiveUniformShadowProgram == &Program
                && (bExplicitlyUnchanged || bLegacyPerViewReuse)
                && Frame.ActiveUniformSlices.Num() == Program.UniformBuffers.Num())
            {
                const FUniformBindingSlice& Previous =
                    Frame.ActiveUniformSlices[BufferIndex];
                const bool bPreviousBlockIsValid =
                    Previous.UploadBlockIndex < static_cast<uint32_t>(Frame.UniformUploadBlocks.Num())
                    && Frame.UniformUploadBlocks[static_cast<int32_t>(Previous.UploadBlockIndex)]
                        .Buffer.Get() == Previous.Buffer;
                if (Previous.Program == &Program
                    && Previous.RegisterSpace == Buffer.RegisterSpace
                    && Previous.Binding == Buffer.Binding
                    && Previous.UniformBufferIndex == static_cast<uint32_t>(BufferIndex)
                    && Previous.Size == RequestedSize
                    && Previous.Buffer
                    && bPreviousBlockIsValid)
                {
                    FUniformBindingSlice& Slice = OutSlices.Emplace();
                    Slice = Previous;
                    Slice.bPreservedSlice = true;
                    bReusedSlice = true;
                }
            }

            if (bReusedSlice)
                continue;

            if (Cursor > std::numeric_limits<uint64_t>::max() - (Alignment - 1))
                return false;
            const uint64_t Offset = ((Cursor + Alignment - 1) / Alignment) * Alignment;
            if (AllocationSize > std::numeric_limits<uint64_t>::max() - Offset)
                return false;

            FUniformBindingSlice& Slice = OutSlices.Emplace();
            Slice.Program = &Program;
            Slice.RegisterSpace = Buffer.RegisterSpace;
            Slice.Binding = Buffer.Binding;
            Slice.UniformBufferIndex = static_cast<uint32_t>(BufferIndex);
            Slice.Offset = Offset;
            Slice.Size = RequestedSize;
            Slice.bPerView = Buffer.bPerView;
            Slice.bPreservedSlice = false;
            Cursor = Offset + AllocationSize;
        }

        if (Cursor > CapacityLimit)
            return false;
        OutEnd = Cursor;
        return true;
    };

    // Populates the reusable flat CPU shadow for the current program and
    // initializes each buffer's backing slice in the selected upload block.
    const auto BindSlicesToBlock = [&](FFrameResources::FUniformUploadBlock& Block,
        uint32_t BlockIndex, uint64_t NewOffset) -> bool
    {
        const int32_t SliceCount = ScratchUniformSlices.Num();
        const size_t SliceCountSize = static_cast<size_t>(SliceCount);

        bool bCanPreserve =
            bPreservePreviousValues
            && ActiveUniformShadowProgram == &Program
            && Frame.ActiveUniformSlices.Num() == Program.UniformBuffers.Num()
            && ActiveUniformShadowOffsets.size() == SliceCountSize
            && ActiveUniformShadowSizes.size() == SliceCountSize;

        if (bCanPreserve)
        {
            for (int32_t Index = 0; Index < SliceCount; ++Index)
            {
                const uint64_t BufferCapacity = Program.UniformBuffers[Index].Size;
                const uint64_t ShadowOffset = ActiveUniformShadowOffsets[static_cast<size_t>(Index)];
                if (ActiveUniformShadowSizes[static_cast<size_t>(Index)] != BufferCapacity
                    || ShadowOffset > ActiveUniformShadow.size()
                    || BufferCapacity > ActiveUniformShadow.size() - ShadowOffset)
                {
                    bCanPreserve = false;
                    break;
                }
            }
        }

        if (!bCanPreserve)
        {
            // Keep stable CPU shadow offsets for the reflected buffer capacities;
            // only the GPU slice's active range varies from draw to draw.
            uint64_t TotalSize = 0;
            ActiveUniformShadowOffsets.resize(SliceCountSize);
            ActiveUniformShadowSizes.resize(SliceCountSize);
            for (int32_t Index = 0; Index < SliceCount; ++Index)
            {
                const uint64_t BufferCapacity = Program.UniformBuffers[Index].Size;
                if (BufferCapacity == 0
                    || TotalSize > std::numeric_limits<uint64_t>::max()
                        - (UniformDirtyChunkSize - 1))
                {
                    return false;
                }

                // Dirty bits cover whole 16-byte chunks. Keep each shadow region
                // on a chunk boundary so clearing one buffer's tail cannot
                // invalidate neighboring buffer data that shares the same chunk.
                TotalSize = ((TotalSize + UniformDirtyChunkSize - 1)
                    / UniformDirtyChunkSize) * UniformDirtyChunkSize;
                if (BufferCapacity > std::numeric_limits<uint64_t>::max() - TotalSize)
                    return false;

                ActiveUniformShadowOffsets[static_cast<size_t>(Index)] = TotalSize;
                ActiveUniformShadowSizes[static_cast<size_t>(Index)] = BufferCapacity;
                TotalSize += BufferCapacity;
            }
            if (TotalSize > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
                return false;

            ActiveUniformShadow.assign(static_cast<size_t>(TotalSize), uint8_t{0});
            ResizeUniformDirtyBits(ActiveUniformShadowDirty, ActiveUniformShadow.size());
            ResizeUniformDirtyBits(ActiveUniformShadowValid, ActiveUniformShadow.size());
            ClearUniformDirtyBits(ActiveUniformShadowDirty);
            ClearUniformDirtyBits(ActiveUniformShadowValid);
        }
        else
        {
            ResizeUniformDirtyBits(ActiveUniformShadowDirty, ActiveUniformShadow.size());
            ResizeUniformDirtyBits(ActiveUniformShadowValid, ActiveUniformShadow.size());

            // If one active prefix grows or shrinks, clear only that buffer's tail.
            // The other constant buffers keep their prior shadow and GPU slices.
            for (int32_t Index = 0; Index < SliceCount; ++Index)
            {
                const uint64_t PreviousSize = Frame.ActiveUniformSlices[Index].Size;
                const uint64_t CurrentSize = ScratchUniformSlices[Index].Size;
                if (PreviousSize == CurrentSize)
                    continue;

                const uint64_t ClearStart = std::min(PreviousSize, CurrentSize);
                const uint64_t ClearEnd = std::max(PreviousSize, CurrentSize);
                const uint64_t ShadowStart =
                    ActiveUniformShadowOffsets[static_cast<size_t>(Index)] + ClearStart;
                const uint64_t ClearSize = ClearEnd - ClearStart;
                if (ShadowStart > ActiveUniformShadow.size()
                    || ClearSize > ActiveUniformShadow.size() - ShadowStart)
                    return false;

                std::memset(ActiveUniformShadow.data() + static_cast<size_t>(ShadowStart),
                    0, static_cast<size_t>(ClearSize));
                ClearUniformDirtyBitsInRange(
                    ActiveUniformShadowDirty, ShadowStart, ClearSize);
                ClearUniformDirtyBitsInRange(
                    ActiveUniformShadowValid, ShadowStart, ClearSize);

                // Dirty tracking is chunk-based. If the tail begins mid-chunk,
                // retain the prefix bytes in that boundary chunk as valid/dirty.
                const uint64_t PrefixChunkStart =
                    (ShadowStart / UniformDirtyChunkSize) * UniformDirtyChunkSize;
                if (PrefixChunkStart < ShadowStart)
                {
                    MarkUniformDirtyRangePair(
                        ActiveUniformShadowDirty, ActiveUniformShadowValid,
                        ActiveUniformShadow.size(), PrefixChunkStart,
                        ShadowStart - PrefixChunkStart);
                }
            }
        }

        for (int32_t Index = 0; Index < SliceCount; ++Index)
        {
            FUniformBindingSlice& Slice = ScratchUniformSlices[Index];
            const size_t OffsetIndex = static_cast<size_t>(Index);
            const uint64_t ShadowOffset = ActiveUniformShadowOffsets[OffsetIndex];
            const uint64_t ShadowCapacity = ActiveUniformShadowSizes[OffsetIndex];
            if (ShadowOffset > ActiveUniformShadow.size()
                || ShadowCapacity > ActiveUniformShadow.size() - ShadowOffset
                || Slice.Size > ShadowCapacity)
                return false;

            if (bCanPreserve && !Slice.bPreservedSlice
                && !ActiveUniformShadowValid.empty())
            {
                const uint64_t ShadowStart = ShadowOffset;
                const uint64_t ShadowEnd = ShadowOffset + Slice.Size;
                VisitUniformDirtyRanges(ActiveUniformShadowValid, ShadowStart, ShadowEnd,
                    [this](uint64_t RunStart, uint64_t RunSize) -> bool
                    {
                        MarkUniformDirtyRange(ActiveUniformShadowDirty,
                            ActiveUniformShadow.size(), RunStart, RunSize);
                        return true;
                    });
            }

            if (!Slice.bPreservedSlice)
            {
                Slice.Buffer = Block.Buffer.Get();
                Slice.UploadBlockIndex = BlockIndex;
            }
            else
            {
                if (!Slice.Buffer
                    || Slice.UploadBlockIndex >= static_cast<uint32_t>(Frame.UniformUploadBlocks.Num())
                    || Frame.UniformUploadBlocks[static_cast<int32_t>(Slice.UploadBlockIndex)]
                        .Buffer.Get() != Slice.Buffer)
                    return false;
            }
        }

        // Exchange rather than copy the slice descriptors; the next call
        // rebuilds the scratch array from the previous active slices.
        Frame.ActiveUniformSlices.Swap(ScratchUniformSlices);
        ActiveUniformShadowProgram = &Program;
        Block.Offset = NewOffset;
        bUniformSliceNeedsUpload = !Frame.ActiveUniformSlices.IsEmpty();
        return true;
    };

    uint32_t BlockIndex = Frame.ActiveUniformUploadBlockIndex;
    for (;;)
    {
        if (BlockIndex < static_cast<uint32_t>(Frame.UniformUploadBlocks.Num()))
        {
            FFrameResources::FUniformUploadBlock& Block =
                Frame.UniformUploadBlocks[static_cast<int32_t>(BlockIndex)];
            if (!Block.Buffer.IsValid() || !Block.Buffer->IsValid())
            {
                ResetUniformShadow();
                return false;
            }

            uint64_t NewOffset = 0;
            ScratchUniformSlices.Empty();
            if (BuildSlices(Block.Offset, NewOffset, ScratchUniformSlices)
                && NewOffset <= Block.Capacity)
            {
                if (!BindSlicesToBlock(Block, BlockIndex, NewOffset))
                {
                    ResetUniformShadow();
                    return false;
                }
                Frame.ActiveUniformUploadBlockIndex = BlockIndex;
                return true;
            }

            ++BlockIndex;
            continue;
        }

        uint64_t RequiredSize = 0;
        ScratchUniformSlices.Empty();
        if (!BuildSlices(0, RequiredSize, ScratchUniformSlices))
        {
            ResetUniformShadow();
            return false;
        }

        const uint64_t DefaultCapacity = 1024ull * 1024ull;
        uint64_t NewCapacity = std::min(DefaultCapacity, CapacityLimit);
        while (NewCapacity < RequiredSize && NewCapacity <= (CapacityLimit / 2ull))
            NewCapacity *= 2ull;
        if (NewCapacity < RequiredSize)
            NewCapacity = RequiredSize;

        FRHIBufferCreateDesc Desc;
        Desc.Size = NewCapacity;
        Desc.Usage = ERHIBufferUsageFlags::Constant | ERHIBufferUsageFlags::TransferDestination;
        Desc.bHostVisible = true;
        Desc.DebugName = "RenderPassFrameUniformUpload";
        TUniquePtr<IRHIBuffer> NewBuffer = Device->CreateBuffer(Desc);
        if (!NewBuffer.IsValid() || !NewBuffer->IsValid())
        {
            ResetUniformShadow();
            return false;
        }

        // A newly-created buffer has undefined contents. Zero it once so every
        // later slice allocation can rely on untouched bytes already being zero.
        if (NewCapacity > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
        {
            ResetUniformShadow();
            return false;
        }
        if (ScratchZeroBytes.size() < static_cast<size_t>(NewCapacity))
            ScratchZeroBytes.assign(static_cast<size_t>(NewCapacity), uint8_t{0});
        if (!NewBuffer->BeginUpdateBatch()
            || !NewBuffer->Update(0, ScratchZeroBytes.data(), NewCapacity))
        {
            NewBuffer->EndUpdateBatch();
            ResetUniformShadow();
            return false;
        }

        const uint32_t NewBlockIndex = static_cast<uint32_t>(Frame.UniformUploadBlocks.Num());
        FFrameResources::FUniformUploadBlock& NewBlock = Frame.UniformUploadBlocks.Emplace();
        NewBlock.Buffer = eastl::move(NewBuffer);
        NewBlock.Capacity = NewCapacity;
        NewBlock.Offset = 0;
        NewBlock.bUpdateBatchActive = true;
        ResizeUniformDirtyBits(NewBlock.DirtyChunks, NewCapacity);
        ClearUniformDirtyBits(NewBlock.DirtyChunks);
        NewBlock.bHasDirtyData = false;
        // Retry the just-created block through the same checked allocation path.
        BlockIndex = NewBlockIndex;
    }
}

bool FRenderPass::WriteUniformData(
    const FShaderProgram& Program,
    int32_t UniformBufferIndex,
    uint32_t Offset,
    const void* Data,
    uint64_t Size)
{
    if (!Data || Size == 0 || CurrentProgram != &Program
        || ActiveUniformShadowProgram != &Program)
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    if (UniformBufferIndex < 0
        || UniformBufferIndex >= Frame.ActiveUniformSlices.Num()
        || UniformBufferIndex >= static_cast<int32_t>(ActiveUniformShadowOffsets.size())
        || UniformBufferIndex >= static_cast<int32_t>(ActiveUniformShadowSizes.size()))
    {
        return false;
    }

    const FUniformBindingSlice& Slice = Frame.ActiveUniformSlices[UniformBufferIndex];
    if (Slice.Program != &Program || !Slice.Buffer
        || Offset > Slice.Size || Size > Slice.Size - Offset
        || Offset > ActiveUniformShadowSizes[static_cast<size_t>(UniformBufferIndex)]
        || Size > ActiveUniformShadowSizes[static_cast<size_t>(UniformBufferIndex)] - Offset)
    {
        return false;
    }

    const uint64_t ShadowOffset =
        ActiveUniformShadowOffsets[static_cast<size_t>(UniformBufferIndex)] + Offset;
    if (ShadowOffset > ActiveUniformShadow.size()
        || Size > ActiveUniformShadow.size() - ShadowOffset)
    {
        return false;
    }

    // Stage uniform bytes in CPU shadow; one flush batches contiguous writes.
    std::copy_n(static_cast<const uint8_t*>(Data), static_cast<size_t>(Size),
        ActiveUniformShadow.data() + static_cast<size_t>(ShadowOffset));
    // AllocateUniformSlices keeps both bitsets sized to the active shadow.
    MarkUniformDirtyRangePair(ActiveUniformShadowDirty, ActiveUniformShadowValid,
        ActiveUniformShadow.size(), ShadowOffset, Size);
    bUniformSliceNeedsUpload = true;
    return true;
}

void FRenderPass::MarkTextureBinding(const FShaderProgram& Program, uint32_t BindingSlot)
{
    if (!bRecording || CurrentProgram != &Program)
        return;

    for (uint32_t ExistingSlot : CurrentBoundTextureSlots)
        if (ExistingSlot == BindingSlot)
            return;
    CurrentBoundTextureSlots.Add(BindingSlot);
}

bool FRenderPass::FlushUniformShadow()
{
    if (!bUniformSliceNeedsUpload)
        return true;
    if (!CurrentProgram || ActiveUniformShadowProgram != CurrentProgram)
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    bool bSuccess = true;
    const auto UpdateUniformRange = [&Frame](
        const FUniformBindingSlice& Slice,
        uint64_t GPUOffset,
        const void* Data,
        uint64_t Size) -> bool
    {
        if (Slice.UploadBlockIndex >= static_cast<uint32_t>(Frame.UniformUploadBlocks.Num()))
            return false;

        FFrameResources::FUniformUploadBlock& Block =
            Frame.UniformUploadBlocks[static_cast<int32_t>(Slice.UploadBlockIndex)];
        if (!Block.Buffer.IsValid() || Block.Buffer.Get() != Slice.Buffer)
            return false;

        if (!Block.bUpdateBatchActive)
        {
            if (!Block.Buffer->BeginUpdateBatch())
                return false;
            Block.bUpdateBatchActive = true;
        }
        return Block.Buffer->Update(GPUOffset, Data, Size);
    };

    for (int32_t Index = 0; Index < Frame.ActiveUniformSlices.Num(); ++Index)
    {
        const FUniformBindingSlice& Slice = Frame.ActiveUniformSlices[Index];
        if (Slice.Program != CurrentProgram)
            continue;
        if (!Slice.Buffer || Index >= static_cast<int32_t>(ActiveUniformShadowOffsets.size())
            || Index >= static_cast<int32_t>(ActiveUniformShadowSizes.size()))
        {
            return false;
        }

        const uint64_t ShadowOffset = ActiveUniformShadowOffsets[static_cast<size_t>(Index)];
        if (ShadowOffset > ActiveUniformShadow.size()
            || Slice.Size > ActiveUniformShadow.size() - ShadowOffset)
        {
            return false;
        }

        if (Slice.Size <= UniformFullUploadThreshold)
        {
            if (Slice.bPreservedSlice)
            {
                bool bHasDirtyViewData = false;
                VisitUniformDirtyRanges(ActiveUniformShadowDirty,
                    ShadowOffset, ShadowOffset + Slice.Size,
                    [&bHasDirtyViewData](uint64_t, uint64_t) -> bool
                    {
                        bHasDirtyViewData = true;
                        return false;
                    });
                if (!bHasDirtyViewData)
                    continue;
            }

            if (!UpdateUniformRange(Slice, Slice.Offset,
                    ActiveUniformShadow.data() + static_cast<size_t>(ShadowOffset),
                    Slice.Size))
                return false;
            if (Slice.UploadBlockIndex < static_cast<uint32_t>(Frame.UniformUploadBlocks.Num()))
            {
                FFrameResources::FUniformUploadBlock& Block =
                    Frame.UniformUploadBlocks[static_cast<int32_t>(Slice.UploadBlockIndex)];
                if (Block.Buffer.Get() == Slice.Buffer)
                {
                    MarkUniformDirtyRange(Block.DirtyChunks, Block.Capacity,
                        Slice.Offset, Slice.Size);
                    Block.bHasDirtyData = true;
                }
            }
            continue;
        }

        const uint64_t ShadowEnd = ShadowOffset + Slice.Size;
        VisitUniformDirtyRanges(ActiveUniformShadowDirty, ShadowOffset, ShadowEnd,
            [&](uint64_t RunStart, uint64_t RunSize) -> bool
            {
                const uint64_t GPUOffset = Slice.Offset + (RunStart - ShadowOffset);
                if (!UpdateUniformRange(Slice, GPUOffset,
                        ActiveUniformShadow.data() + static_cast<size_t>(RunStart),
                        RunSize))
                {
                    bSuccess = false;
                    return false;
                }
                if (Slice.UploadBlockIndex < static_cast<uint32_t>(Frame.UniformUploadBlocks.Num()))
                {
                    FFrameResources::FUniformUploadBlock& Block =
                        Frame.UniformUploadBlocks[static_cast<int32_t>(Slice.UploadBlockIndex)];
                    if (Block.Buffer.Get() == Slice.Buffer)
                    {
                        MarkUniformDirtyRange(Block.DirtyChunks, Block.Capacity,
                            GPUOffset, RunSize);
                        Block.bHasDirtyData = true;
                    }
                }
                return true;
            });
        if (!bSuccess)
            return false;
    }

    ClearUniformDirtyBits(ActiveUniformShadowDirty);
    bUniformSliceNeedsUpload = false;
    return true;
}

bool FRenderPass::RefreshProgramBindings(FShaderProgram& Program)
{
    if (!bRecording || CurrentProgram != &Program)
        return false;

    if (!FlushUniformShadow())
        return false;

    // Program resource bindings are borrowed references. A binding is eligible
    // for this draw only after the active program use explicitly rebound its slot.
    for (const FShaderProgram::FResourceBinding& Resource : Program.ResourceBindings)
    {
        if (Resource.Type != ERHIResourceBindingType::SampledTexture
            && Resource.Type != ERHIResourceBindingType::StorageTexture
            && Resource.Type != ERHIResourceBindingType::Sampler)
            continue;

        bool bIsBound = false;
        for (uint32_t BoundSlot : CurrentBoundTextureSlots)
            if (BoundSlot == Resource.BindingSlot)
            {
                bIsBound = true;
                break;
            }
        if (!bIsBound || !Resource.Texture)
            return false;
    }

    FFrameResources& Frame = GetActiveFrameResources();
    if (Frame.ActiveUniformSlices.Num() != Program.UniformBuffers.Num())
        return false;

    ScratchDynamicOffsets.Empty();
    ScratchDynamicUniformBuffers.SetNum(Program.UniformBuffers.Num());
    ScratchUniformBufferSizes.SetNum(Program.UniformBuffers.Num());
    for (int32_t Index = 0; Index < Frame.ActiveUniformSlices.Num(); ++Index)
    {
        const FUniformBindingSlice& Slice = Frame.ActiveUniformSlices[Index];
        if (Slice.Program != &Program
            || Slice.UniformBufferIndex != static_cast<uint32_t>(Index)
            || !Slice.Buffer
            || Slice.Size == 0
            || Slice.Size > std::numeric_limits<uint32_t>::max())
        {
            return false;
        }

        ScratchDynamicUniformBuffers[Index] = Slice.Buffer;
        ScratchUniformBufferSizes[Index] = static_cast<uint32_t>(Slice.Size);
        FRHIBindingOffset& Offset = ScratchDynamicOffsets.Emplace();
        Offset.RegisterSpace = Slice.RegisterSpace;
        Offset.Binding = Slice.Binding;
        Offset.Offset = Slice.Offset;
    }

    const uint64_t ResourceGeneration = Program.GetResourceGeneration();
    // Generation-mismatched entries are left untouched until this frame slot
    // is reused after its fence completes. The cache key below naturally skips
    // them for the current recording.
    FFrameResources::FProgramBindingCache* Cache = nullptr;
    for (FFrameResources::FProgramBindingCache& Candidate : Frame.ProgramBindingCaches)
    {
        if (Candidate.Program != &Program
            || Candidate.ResourceGeneration != ResourceGeneration
            || Candidate.DynamicUniformBuffers.Num() != ScratchDynamicUniformBuffers.Num()
            || Candidate.DynamicUniformSizes.Num() != ScratchUniformBufferSizes.Num())
        {
            continue;
        }

        bool bSameBindings = true;
        for (int32_t Index = 0; Index < ScratchUniformBufferSizes.Num(); ++Index)
        {
            if (Candidate.DynamicUniformBuffers[Index] != ScratchDynamicUniformBuffers[Index]
                || Candidate.DynamicUniformSizes[Index] != ScratchUniformBufferSizes[Index])
            {
                bSameBindings = false;
                break;
            }
        }
        if (bSameBindings)
        {
            Cache = &Candidate;
            break;
        }
    }

    if (!Cache)
    {
        // The per-slot cache is trimmed at Begin(), after its previous fence
        // completed. Allow this recording to append entries without destroying
        // binding sets already referenced by earlier commands in this frame.
        const int32_t CacheIndex = Frame.ProgramBindingCaches.Num();
        FFrameResources::FProgramBindingCache& NewCache = Frame.ProgramBindingCaches.Emplace();
        NewCache.Program = &Program;
        NewCache.ResourceGeneration = ResourceGeneration;
        for (const TSharedPtr<FShaderProgram>& Retained : Frame.RetainedPrograms)
        {
            if (Retained.Get() == &Program)
            {
                NewCache.ProgramOwner = Retained;
                break;
            }
        }
        NewCache.DynamicUniformBuffers = ScratchDynamicUniformBuffers;
        NewCache.DynamicUniformSizes = ScratchUniformBufferSizes;
        const double BindingSetCreateStartSeconds =
            bCapturePerformance ? FPlatformTime::Seconds() : 0.0;
        NewCache.BindingSets = Program.CreateBindingSets(
            *Device, ScratchDynamicUniformBuffers, &ScratchUniformBufferSizes);
        if (bCapturePerformance)
        {
            PerformanceBindingSetCreateMilliseconds +=
                (FPlatformTime::Seconds() - BindingSetCreateStartSeconds) * 1000.0;
            PerformanceBindingSetCreateCount +=
                static_cast<uint32_t>(NewCache.BindingSets.Num());
        }
        if (NewCache.BindingSets.Num() != Program.ResourceLayouts.Num())
        {
            Frame.ProgramBindingCaches.RemoveAt(CacheIndex);
            return false;
        }
        Cache = &NewCache;
    }

    for (uint32_t LayoutIndex = 0; LayoutIndex < static_cast<uint32_t>(Cache->BindingSets.Num()); ++LayoutIndex)
    {
        TUniquePtr<IRHIBindingSet>& BindingSet = Cache->BindingSets[static_cast<int32_t>(LayoutIndex)];
        if (!BindingSet.IsValid() || !BindingSet->GetDesc().Layout)
            return false;
        const uint32_t RegisterSpace =
            BindingSet->GetDesc().Layout->GetDesc().RegisterSpace;
        if (!Frame.CommandList->SetBindingSet(
                RegisterSpace, *BindingSet, ScratchDynamicOffsets.GetData(),
                static_cast<uint32_t>(ScratchDynamicOffsets.Num())))
        {
            return false;
        }
    }
    return true;
}
bool FRenderPass::BindTexture(uint8_t, const FShaderUniform& Sampler, FTexture& Texture)
{
    if (!bRecording || !CurrentProgram || !Sampler.IsValid() || !Texture.IsValid())
        return false;
    return CurrentProgram->BindTexture(*this, Sampler.GetDesc().Name.CStr(), Texture);
}
bool FRenderPass::SetUniform(const FShaderUniform& Uniform, const void* Data, uint16_t Count)
{
    return CurrentProgram && Uniform.IsValid()
        && CurrentProgram->SetUniform(*this, Uniform.GetDesc().Name.CStr(), Data, Count);
}
bool FRenderPass::SetUniformResolved(
    const FShaderProgramParameter& Parameter,
    const void* Data,
    uint32_t UploadSize)
{
    return CurrentProgram
        && CurrentProgram->SetUniformDataResolved(*this, Parameter, Data, UploadSize);
}
bool FRenderPass::Draw(uint32_t VertexCount, uint32_t FirstVertex)
{
    return bRecording && CurrentProgram && CurrentPipeline && VertexCount
        && RefreshProgramBindings(*CurrentProgram)
        && GetActiveFrameResources().CommandList->Draw(VertexCount, 1, FirstVertex, 0);
}
bool FRenderPass::DrawInstanced(
    uint32_t VertexCount, uint32_t InstanceCount, uint32_t FirstVertex, uint32_t FirstInstance)
{
    return bRecording && CurrentProgram && CurrentPipeline
        && VertexCount && InstanceCount
        && RefreshProgramBindings(*CurrentProgram)
        && GetActiveFrameResources().CommandList->Draw(
            VertexCount, InstanceCount, FirstVertex, FirstInstance);
}

bool FRenderPass::DrawIndexed(
    uint32_t IndexCount, uint32_t FirstIndex, int32_t VertexOffset)
{
    return bRecording && CurrentProgram && CurrentPipeline && IndexCount
        && RefreshProgramBindings(*CurrentProgram)
        && GetActiveFrameResources().CommandList->DrawIndexed(
            IndexCount, 1, FirstIndex, VertexOffset, 0);
}

bool FRenderPass::DrawIndexedInstanced(
    uint32_t IndexCount,
    uint32_t InstanceCount,
    uint32_t FirstIndex,
    uint32_t FirstInstance,
    int32_t VertexOffset)
{
    return bRecording && CurrentProgram && CurrentPipeline
        && IndexCount && InstanceCount
        && RefreshProgramBindings(*CurrentProgram)
        && GetActiveFrameResources().CommandList->DrawIndexed(
            IndexCount, InstanceCount, FirstIndex, VertexOffset, FirstInstance);
}

bool FRenderPass::DrawIndexedIndirect(
    FStorageBuffer& Arguments,
    uint64_t Offset,
    uint32_t DrawCount,
    uint32_t Stride)
{
    if (!bRecording || !CurrentProgram || !CurrentPipeline
        || !CurrentIndexBuffer || !CurrentIndexBuffer->IsValid()
        || !Arguments.IsValid() || !Arguments.Desc.bIndirectArguments
        || DrawCount == 0 || Stride < 20 || (Stride % 4) != 0 || (Offset % 4) != 0
        || !RefreshProgramBindings(*CurrentProgram))
    {
        return false;
    }

    bool bPrepared = false;
    for (const FPendingIndirectBuffer& Pending : PendingIndirectBuffers)
        if (Pending.Buffer == &Arguments)
        {
            bPrepared = true;
            break;
        }
    if (!bPrepared || Offset > Arguments.Desc.Size)
        return false;

    const uint64_t AdditionalDraws = static_cast<uint64_t>(DrawCount) - 1;
    if (AdditionalDraws > (std::numeric_limits<uint64_t>::max() - 20ull) / Stride)
        return false;
    const uint64_t RequiredBytes = AdditionalDraws * Stride + 20ull;
    if (RequiredBytes > static_cast<uint64_t>(Arguments.Desc.Size) - Offset)
        return false;

    return GetActiveFrameResources().CommandList->DrawIndexedIndirect(
        *Arguments.Resource, Offset, DrawCount, Stride);
}

bool FRenderPass::Submit(bool bPresentWindowFrame)
{
    if (!Queue || !bHasActiveFrame)
        return false;

    FRenderTargetResource::FWindowFrameResources* WindowFrame = nullptr;
    uint64_t WindowFrameSignalValue = 0;
    if (bPresentWindowFrame)
    {
        if (!bWindowPass || !Target || !Target->bFrameActive
            || !Target->bHasActiveWindowFrame || !Target->SwapChain.IsValid())
        {
            return false;
        }

        WindowFrame = &Target->GetActiveWindowFrameResources();
        if (!WindowFrame->Fence.IsValid())
            return false;
        WindowFrameSignalValue = WindowFrame->FenceValue + 1;
    }

    FRHIQueueSubmitDesc Desc;
    Desc.CommandLists.Add(GetActiveFrameResources().CommandList.Get());
    const bool bNeedsAcquireWait =
        bWindowPass && Target && !Target->bAcquireFenceConsumed;
    if (bNeedsAcquireWait)
    {
        if (!Target->AcquiredImageFence)
            return false;

        FRHIQueueFencePoint AcquireWait;
        AcquireWait.Fence = Target->AcquiredImageFence;
        AcquireWait.Value = 0; // Binary acquire semaphores ignore timeline values.
        Desc.Waits.Add(AcquireWait);
    }
    for (const FRHIQueueFencePoint& ComputeWait : PendingComputeWaits)
    {
        if (!ComputeWait.Fence || ComputeWait.Value == 0)
            return false;
        Desc.Waits.Add(ComputeWait);
    }
    FRHIQueueFencePoint Signal;
    FFrameResources& Frame = GetActiveFrameResources();
    Signal.Fence = Frame.Fence.Get();
    Signal.Value = Frame.FenceValue + 1;
    Desc.Signals.Add(Signal);

    if (bPresentWindowFrame)
    {
        FRHIQueueFencePoint WindowSignal;
        WindowSignal.Fence = WindowFrame->Fence.Get();
        WindowSignal.Value = WindowFrameSignalValue;
        Desc.Signals.Add(WindowSignal);
    }

    // One device-wide graphics timeline gives renderer scene retirement a
    // monotonic completion point across all render targets and their frame rings.
    FRenderDevice* RenderDevice = Target ? Target->RenderDevice : nullptr;
    IRHIFence* RetirementFence = RenderDevice
        ? RenderDevice->GetGraphicsRetirementFence() : nullptr;
    const uint64_t RetirementValue = RenderDevice
        ? RenderDevice->GetNextGraphicsRetirementValue() : 0;
    if (RetirementFence && RetirementValue != 0)
    {
        FRHIQueueFencePoint RetirementSignal;
        RetirementSignal.Fence = RetirementFence;
        RetirementSignal.Value = RetirementValue;
        Desc.Signals.Add(RetirementSignal);
    }

    const double QueueSubmitStartSeconds =
        bCapturePerformance ? FPlatformTime::Seconds() : 0.0;
    const bool bQueueSubmitSucceeded = RHIIsSuccess(Queue->Submit(Desc));
    if (bCapturePerformance)
        PerformanceQueueSubmitMilliseconds +=
            (FPlatformTime::Seconds() - QueueSubmitStartSeconds) * 1000.0;
    if (!bQueueSubmitSucceeded)
        return false;
    if (bNeedsAcquireWait)
        Target->bAcquireFenceConsumed = true;
    Frame.FenceValue = Signal.Value;
    if (bPresentWindowFrame)
        WindowFrame->FenceValue = WindowFrameSignalValue;
    for (const FPendingIndirectBuffer& Pending : PendingIndirectBuffers)
        if (Pending.Buffer)
            Pending.Buffer->CurrentState = ERHIResourceState::IndirectArgument;
    if (RetirementFence && RetirementValue != 0)
        RenderDevice->CommitGraphicsRetirementValue(RetirementValue);
    return true;
}
bool FRenderPass::End(bool bPresentWindowFrame)
{
    if (!bRecording || !bHasActiveFrame)
        return false;

    // Treat finalization as an optimization request. If this pass cannot safely
    // own presentation, submit it normally and let FRenderTargetResource::EndFrame
    // perform the final transition using its existing fallback path.
    const bool bFinalizeWindowFrame = bPresentWindowFrame
        && bWindowPass && Target && Target->bFrameActive
        && Target->bHasActiveWindowFrame && Target->AcquiredColorImage
        && Target->SwapChain.IsValid();

    FFrameResources& Frame = GetActiveFrameResources();
    bool bUniformUploadsEnded = true;
    for (FFrameResources::FUniformUploadBlock& Block : Frame.UniformUploadBlocks)
    {
        if (!Block.bUpdateBatchActive)
            continue;

        const bool bEnded = Block.Buffer.IsValid() && Block.Buffer->EndUpdateBatch();
        Block.bUpdateBatchActive = false;
        bUniformUploadsEnded = bEnded && bUniformUploadsEnded;
    }

    const bool bRenderPassEnded = Frame.CommandList->EndRenderPass();

    TArray<FRHIResourceBarrierDesc>& EndBarriers = Frame.EndBarriers;
    EndBarriers.Empty();
    if (bFinalizeWindowFrame)
    {
        FRHIResourceBarrierDesc PresentEnd;
        PresentEnd.Resource = Target->AcquiredColorImage;
        // Begin() transitions the acquired swapchain image to RenderTarget
        // for this pass, regardless of its state before Begin().
        PresentEnd.Before = ERHIResourceState::RenderTarget;
        PresentEnd.After = ERHIResourceState::Present;
        EndBarriers.Add(PresentEnd);
    }
    else if (!bWindowPass && Target)
    {
        if (Target->ColorTexture.GetRHITextureView())
        {
            FRHIResourceBarrierDesc ColorEnd;
            ColorEnd.Resource = Target->ColorTexture.GetRHITextureView();
            ColorEnd.Before = ERHIResourceState::RenderTarget;
            ColorEnd.After = ERHIResourceState::ShaderResource;
            EndBarriers.Add(ColorEnd);
        }
        for (const TUniquePtr<FTexture>& Attachment : Target->AdditionalColorTextures)
        {
            if (!Attachment.IsValid() || !Attachment->GetRHITextureView())
                continue;
            FRHIResourceBarrierDesc ColorEnd;
            ColorEnd.Resource = Attachment->GetRHITextureView();
            ColorEnd.Before = ERHIResourceState::RenderTarget;
            ColorEnd.After = ERHIResourceState::ShaderResource;
            EndBarriers.Add(ColorEnd);
        }
    }

    if (!bGraphManagedDepthTransitions && Target
        && Target->bSampleableDepth && Target->DepthTexture.GetRHITextureView())
    {
        FRHIResourceBarrierDesc DepthEnd;
        DepthEnd.Resource = Target->DepthTexture.GetRHITextureView();
        DepthEnd.Before = ERHIResourceState::DepthWrite;
        DepthEnd.After = ERHIResourceState::DepthRead;
        EndBarriers.Add(DepthEnd);
    }

    const bool bBarriersRecorded = bRenderPassEnded && (EndBarriers.IsEmpty()
        || Frame.CommandList->ResourceBarrier(
            EndBarriers.GetData(), static_cast<uint32_t>(EndBarriers.Num())));
    const bool bCommandListEnded = Frame.CommandList->End();
    const bool bSubmitted = bCommandListEnded && bBarriersRecorded
        && bUniformUploadsEnded && Submit(bFinalizeWindowFrame);
    bool bPresented = true;

    if (bSubmitted)
    {
        if (bFinalizeWindowFrame)
        {
            FRenderTargetResource::FWindowFrameResources& WindowFrame =
                Target->GetActiveWindowFrameResources();
            Target->AcquiredColorState = ERHIResourceState::Present;
            if (Target->AcquiredImageIndex
                < static_cast<uint32_t>(Target->SwapChainImageStates.Num()))
            {
                Target->SwapChainImageStates[static_cast<int32_t>(Target->AcquiredImageIndex)] =
                    ERHIResourceState::Present;
            }

            FRHIQueueFencePoint WaitPoint;
            WaitPoint.Fence = WindowFrame.Fence.Get();
            WaitPoint.Value = WindowFrame.FenceValue;
            const double PresentStartSeconds =
                bCapturePerformance ? FPlatformTime::Seconds() : 0.0;
            const ERHIResult PresentResult = Target->SwapChain->Present(&WaitPoint, 1);
            if (bCapturePerformance)
                PerformancePresentMilliseconds =
                    (FPlatformTime::Seconds() - PresentStartSeconds) * 1000.0;
            bPresented = RHIIsSuccess(PresentResult);

            // The queue submission has consumed the acquire semaphore and
            // signaled the window fence even if the presentation request fails.
            Target->bFrameActive = false;
            Target->bHasActiveWindowFrame = false;
            Target->AcquiredColorImage = nullptr;
            Target->AcquiredImageFence = nullptr;
            Target->bAcquireFenceConsumed = false;
            Target->AcquiredImageIndex = 0;

            if (!bPresented)
                TELOS_LOG(LogCore, Warning, "[RenderCore] Failed to present the finalized window frame.");
        }
        else if (bWindowPass)
        {
            Target->AcquiredColorState = ERHIResourceState::RenderTarget;
        }
        else if (Target->ColorTexture.GetRHITextureView())
        {
            Target->ColorState = ERHIResourceState::ShaderResource;
            for (ERHIResourceState& State : Target->AdditionalColorStates)
                State = ERHIResourceState::ShaderResource;
        }

        if (Target->DepthTexture.GetRHITextureView() && !bGraphManagedDepthTransitions)
            Target->DepthState = Target->bSampleableDepth
                ? ERHIResourceState::DepthRead : ERHIResourceState::DepthWrite;
    }
    else
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Failed to finish/submit render pass '{}' (renderPassEnded={}, barriersRecorded={}, commandListEnded={}).",
            DebugName ? DebugName : "<unnamed>",
            bRenderPassEnded, bBarriersRecorded, bCommandListEnded);
    }

    if (bCapturePerformance)
    {
        const double TotalMilliseconds =
            (FPlatformTime::Seconds() - PerformancePassStartSeconds) * 1000.0;
        FDashboardRenderPassTelemetry Metrics;
        const char* PassName = DebugName ? DebugName : "<unnamed>";
        const size_t NameLength = std::min(std::strlen(PassName), sizeof(Metrics.Name) - 1);
        std::memcpy(Metrics.Name, PassName, NameLength);
        Metrics.bWindowPass = bWindowPass;
        Metrics.bSucceeded = bSubmitted && bPresented;
        Metrics.BindingSetCreates = PerformanceBindingSetCreateCount;
        Metrics.FenceWaitMilliseconds = PerformanceFenceWaitMilliseconds;
        Metrics.BindingCacheResetMilliseconds = PerformanceBindingCacheResetMilliseconds;
        Metrics.FramebufferCreateMilliseconds = PerformanceFramebufferCreateMilliseconds;
        Metrics.BindingSetCreateMilliseconds = PerformanceBindingSetCreateMilliseconds;
        Metrics.QueueSubmitMilliseconds = PerformanceQueueSubmitMilliseconds;
        Metrics.PresentMilliseconds = PerformancePresentMilliseconds;
        Metrics.TotalMilliseconds = TotalMilliseconds;
        FConsoleDashboard::Get().PublishRenderPassTelemetry(Metrics);
    }

    bRecording = false;
    bGraphManagedDepthTransitions = false;
    CurrentProgram = nullptr;
    CurrentPipeline = nullptr;
    CurrentBoundTextureSlots.Empty();
    CurrentVertexBuffer = nullptr;
    CurrentVertexBufferGeneration = 0;
    CurrentIndexBuffer = nullptr;
    CurrentIndexBufferGeneration = 0;
    BoundPipelineProgram = nullptr;
    BoundPipelineProgramGeneration = 0;
    bHasBoundPipeline = false;
    ResetUniformShadow();
    AcquiredColorImage = nullptr;
    bHasActiveFrame = false;
    PendingIndirectBuffers.Empty();
    PendingGraphBarriers.Empty();
    PendingComputeWaits.Empty();
    return bSubmitted && bPresented;
}
bool FRenderPass::Abort()
{
    if (!bRecording || !bHasActiveFrame)
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    bool bSucceeded = true;
    for (FFrameResources::FUniformUploadBlock& Block : Frame.UniformUploadBlocks)
    {
        if (!Block.bUpdateBatchActive)
            continue;
        const bool bEnded = Block.Buffer.IsValid() && Block.Buffer->EndUpdateBatch();
        Block.bUpdateBatchActive = false;
        bSucceeded = bEnded && bSucceeded;
    }

    const bool bRenderPassEnded = Frame.CommandList->EndRenderPass();
    const bool bCommandListEnded = Frame.CommandList->End();
    bSucceeded = bRenderPassEnded && bCommandListEnded && bSucceeded;

    // Keep the frame's resource owners alive until the command allocator is
    // reset on the next Begin(). The list was not submitted, but its encoded
    // backend references may remain until that reset.
    Frame.ActiveUniformSlices.Empty();

    bRecording = false;
    bGraphManagedDepthTransitions = false;
    CurrentProgram = nullptr;
    CurrentPipeline = nullptr;
    CurrentBoundTextureSlots.Empty();
    CurrentVertexBuffer = nullptr;
    CurrentVertexBufferGeneration = 0;
    CurrentIndexBuffer = nullptr;
    CurrentIndexBufferGeneration = 0;
    BoundPipelineProgram = nullptr;
    BoundPipelineProgramGeneration = 0;
    bHasBoundPipeline = false;
    ResetUniformShadow();
    AcquiredColorImage = nullptr;
    bHasActiveFrame = false;
    PendingIndirectBuffers.Empty();
    PendingGraphBarriers.Empty();
    PendingComputeWaits.Empty();
    return bSucceeded;
}

FRenderTargetResource::~FRenderTargetResource() { Destroy(); }

bool FRenderTargetResource::Create(FRenderDevice& InDevice, const FRenderTargetResourceDesc& Desc)
{
    Destroy();
    if (!InDevice.IsInitialized() || !Desc.Width || !Desc.Height)
        return false;

    RenderDevice = &InDevice;
    Device = InDevice.GetRHI();
    if (!Device)
    {
        RenderDevice = nullptr;
        return false;
    }
    Width = Desc.Width;
    Height = Desc.Height;
    bWindowTarget = Desc.bWindow;
    ColorFormat = ToRHIFormat(Desc.ColorFormat);
    DepthFormat = ToRHIFormat(Desc.DepthFormat);
    AdditionalColorFormats.Empty();
    AdditionalColorStates.Empty();
    if (Desc.bWindow && !Desc.AdditionalColorFormats.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore] Additional color attachments are currently supported on offscreen targets only.");
        Destroy();
        return false;
    }
    if (Desc.ColorFormat == EPixelFormat::Unknown && !Desc.AdditionalColorFormats.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore] Additional color attachments require attachment 0 to be defined.");
        Destroy();
        return false;
    }
    const FRHIDeviceCapabilities DeviceCapabilities = Device->GetCapabilities();
    const uint32_t RequestedColorAttachmentCount =
        (Desc.ColorFormat != EPixelFormat::Unknown ? 1u : 0u)
        + static_cast<uint32_t>(Desc.AdditionalColorFormats.Num());
    if (DeviceCapabilities.bIsKnown
        && RequestedColorAttachmentCount > DeviceCapabilities.MaxColorAttachments)
    {
        TELOS_LOG(LogCore, Error, "[RenderCore] Requested color attachment count exceeds device limits.");
        Destroy();
        return false;
    }
    for (EPixelFormat Format : Desc.AdditionalColorFormats)
    {
        const ERHIFormat NativeFormat = ToRHIFormat(Format);
        if (NativeFormat == ERHIFormat::Unknown || Format == EPixelFormat::D24S8
            || Format == EPixelFormat::D32Float)
        {
            TELOS_LOG(LogCore, Error, "[RenderCore] Invalid additional color attachment format.");
            Destroy();
            return false;
        }
        const FRHIFormatCapabilities FormatCaps = Device->GetFormatCapabilities(NativeFormat);
        if (!FormatCaps.bIsKnown || !FormatCaps.bRenderTarget || !FormatCaps.bSampled)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderCore] Additional color attachment format must support render-target and sampled usage.");
            Destroy();
            return false;
        }
        AdditionalColorFormats.Add(NativeFormat);
        AdditionalColorStates.Add(ERHIResourceState::Undefined);
    }
    bColorStorage = Desc.bColorStorage;
    bSampleableDepth = Desc.bSampleableDepth;
    if (DepthFormat != ERHIFormat::Unknown
        && !IsUsableDepthFormat(*Device, DepthFormat))
    {
        const ERHIFormat PreferredDepthFormat = DepthFormat;
        DepthFormat = IsUsableDepthFormat(*Device, ERHIFormat::D32Float)
            ? ERHIFormat::D32Float
            : (IsUsableDepthFormat(*Device, ERHIFormat::D24S8)
                ? ERHIFormat::D24S8 : ERHIFormat::Unknown);
        if (DepthFormat == ERHIFormat::Unknown)
        {
            const FRHIFormatCapabilities D32Caps =
                Device->GetFormatCapabilities(ERHIFormat::D32Float);
            const FRHIFormatCapabilities D24Caps =
                Device->GetFormatCapabilities(ERHIFormat::D24S8);
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Device has no usable single-sample depth-stencil attachment format (D32: known={}, depth={}, sampled={}, samples=0x{:X}; D24S8: known={}, depth={}, sampled={}, samples=0x{:X}); creating target without depth.",
                D32Caps.bIsKnown, D32Caps.bDepthStencil, D32Caps.bSampled,
                D32Caps.SupportedSampleCounts,
                D24Caps.bIsKnown, D24Caps.bDepthStencil, D24Caps.bSampled,
                D24Caps.SupportedSampleCounts);
        }
        else
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Requested depth attachment format {} is unsupported; using {}.",
                static_cast<uint32_t>(PreferredDepthFormat), static_cast<uint32_t>(DepthFormat));
        }
    }
    ColorState = ERHIResourceState::Undefined;
    DepthState = ERHIResourceState::Undefined;
    ClearColor = FLinearColor(0.055f, 0.065f, 0.085f, 1.0f);

    if (bWindowTarget)
    {
        FRHISurfaceDesc SurfaceDesc;
        SurfaceDesc.Window = Desc.Window;
        SurfaceDesc.Width = Width;
        SurfaceDesc.Height = Height;
        SurfaceDesc.DebugName = "RenderCoreWindowSurface";
        Surface = Device->CreateSurface(SurfaceDesc);
        if (!Surface.IsValid() || !Surface->IsValid())
        {
            Destroy();
            return false;
        }

        FRHISwapChainDesc SwapDesc;
        SwapDesc.Surface = Surface.Get();
        SwapDesc.Width = Width;
        SwapDesc.Height = Height;
        SwapDesc.ColorFormat = ColorFormat;
        SwapDesc.DepthStencilFormat = DepthFormat;
        SwapDesc.bVSync = Desc.bVSync;
        SwapDesc.DebugName = "RenderCoreWindowSwapChain";
        SwapChain = Device->CreateSwapChain(SwapDesc);
        if (!SwapChain.IsValid() || !SwapChain->IsValid())
        {
            Destroy();
            return false;
        }
        // Use the backend's actual swap-chain image format for pipeline creation.
        ColorFormat = SwapChain->GetDesc().ColorFormat;

        GraphicsQueue = Device->GetCommandQueue(ERHICommandQueueType::Graphics);
        if (!GraphicsQueue)
        {
            Destroy();
            return false;
        }

        for (uint32_t Index = 0; Index < WindowFrameResourceCount; ++Index)
        {
            FWindowFrameResources& Frame = WindowFrameResources.Emplace();
            Frame.Allocator = Device->CreateCommandAllocator(ERHICommandQueueType::Graphics);
            if (Frame.Allocator.IsValid())
                Frame.CommandList = Device->CreateCommandList(ERHICommandQueueType::Graphics, *Frame.Allocator);
            Frame.Fence = Device->CreateFence();
            if (!Frame.Allocator.IsValid() || !Frame.CommandList.IsValid() || !Frame.Fence.IsValid())
            {
                TELOS_LOG(LogCore, Error,
                    "[RenderCore] Failed to allocate window frame resources (index={}, allocator={}, commands={}, fence={}).",
                    Index, Frame.Allocator.IsValid(), Frame.CommandList.IsValid(), Frame.Fence.IsValid());
                Destroy();
                return false;
            }
        }

        for (uint32_t Index = 0; Index < SwapChain->GetDesc().BufferCount; ++Index)
            SwapChainImageStates.Add(ERHIResourceState::Undefined);

        if (!CreateDepthAttachment())
        {
            TELOS_LOG(LogCore, Error,
                "[RenderCore] Failed to create the window depth attachment (format={}, extent={}x{}, sampleable={}).",
                static_cast<uint32_t>(DepthFormat), Width, Height, bSampleableDepth);
            Destroy();
            return false;
        }
    }
    else if (!RecreateOffscreenAttachments())
    {
        Destroy();
        return false;
    }

    PrimaryPass = CreatePass(bWindowTarget ? "SurfaceWindowCommands" : "RenderTargetCommands");
    if (!PrimaryPass.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[RenderCore] Failed to create primary render pass '{}'.",
            bWindowTarget ? "SurfaceWindowCommands" : "RenderTargetCommands");
        Destroy();
        return false;
    }
    return true;
}

bool FRenderTargetResource::CreateDepthAttachment()
{
    if (!RenderDevice || !Device)
        return false;

    DepthTexture.Destroy();
    if (DepthFormat == ERHIFormat::Unknown)
        return true;

    // Try the requested format first, followed by the other supported depth
    // formats. For sampleable depth, the texture + view creation is the final
    // capability test; a format-query bit alone must not reject it.
    const ERHIFormat Candidates[] = {
        DepthFormat,
        ERHIFormat::D32Float,
        ERHIFormat::D24S8
    };
    const ERHIFormat RequestedFormat = DepthFormat;
    for (uint32_t Index = 0; Index < 3; ++Index)
    {
        const ERHIFormat CandidateFormat = Candidates[Index];
        if (CandidateFormat == ERHIFormat::Unknown
            || (Index > 0 && CandidateFormat == Candidates[0])
            || (Index > 1 && CandidateFormat == Candidates[1])
            || !IsUsableDepthFormat(*Device, CandidateFormat))
        {
            continue;
        }

        FTextureDesc DepthDesc;
        DepthDesc.Width = Width;
        DepthDesc.Height = Height;
        DepthDesc.Format = ToPixelFormat(CandidateFormat);
        DepthDesc.bRenderTarget = true;
        DepthDesc.bSampleable = bSampleableDepth;
        if (DepthDesc.IsValid() && DepthTexture.Create(*RenderDevice, DepthDesc))
        {
            DepthFormat = CandidateFormat;
            if (CandidateFormat != RequestedFormat)
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore] Could not create depth texture with requested format {}; using {} instead.",
                    static_cast<uint32_t>(RequestedFormat),
                    static_cast<uint32_t>(CandidateFormat));
            }
            return true;
        }

        DepthTexture.Destroy();
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Could not create {} depth texture with format {}; trying another attachment format.",
            bSampleableDepth ? "sampleable" : "non-sampleable",
            static_cast<uint32_t>(CandidateFormat));
    }

    DepthFormat = ERHIFormat::Unknown;
    TELOS_LOG(LogCore, Warning,
        "[RenderCore] No depth texture could be created (sampleable={}); continuing without a depth attachment.",
        bSampleableDepth);
    return true;
}

bool FRenderTargetResource::RecreateOffscreenAttachments()
{
    if (!Device)
        return false;

    AdditionalColorTextures.Empty();
    AdditionalColorStates.SetNum(AdditionalColorFormats.Num());
    for (ERHIResourceState& State : AdditionalColorStates)
        State = ERHIResourceState::Undefined;

    if (ColorFormat != ERHIFormat::Unknown)
    {
        FTextureDesc ColorDesc;
        ColorDesc.Width = Width;
        ColorDesc.Height = Height;
        ColorDesc.Format = ColorFormat == ERHIFormat::BGRA8Unorm ? EPixelFormat::BGRA8
            : (ColorFormat == ERHIFormat::RGBA8Srgb ? EPixelFormat::RGBA8Srgb
            : (ColorFormat == ERHIFormat::RGBA16Float ? EPixelFormat::RGBA16Float
            : (ColorFormat == ERHIFormat::RGBA32Float ? EPixelFormat::RGBA32Float : EPixelFormat::RGBA8)));
        ColorDesc.bRenderTarget = true;
        ColorDesc.bStorage = bColorStorage;
        if (!ColorTexture.Create(*RenderDevice, ColorDesc))
            return false;
    }

    for (ERHIFormat NativeFormat : AdditionalColorFormats)
    {
        FTextureDesc ColorDesc;
        ColorDesc.Width = Width;
        ColorDesc.Height = Height;
        ColorDesc.Format = NativeFormat == ERHIFormat::BGRA8Unorm ? EPixelFormat::BGRA8
            : (NativeFormat == ERHIFormat::RGBA8Srgb ? EPixelFormat::RGBA8Srgb
            : (NativeFormat == ERHIFormat::RGBA16Float ? EPixelFormat::RGBA16Float
            : (NativeFormat == ERHIFormat::RGBA32Float ? EPixelFormat::RGBA32Float : EPixelFormat::RGBA8)));
        ColorDesc.bRenderTarget = true;
        ColorDesc.bStorage = bColorStorage;
        TUniquePtr<FTexture> Attachment = MakeUnique<FTexture>();
        if (!Attachment->Create(*RenderDevice, ColorDesc))
            return false;
        AdditionalColorTextures.Add(eastl::move(Attachment));
    }

    if (!CreateDepthAttachment())
        return false;

    FRHIFramebufferDesc Desc;
    if (IRHITextureView* ColorView = ColorTexture.GetRHITextureView())
        Desc.ColorAttachments.Add(ColorView);
    for (const TUniquePtr<FTexture>& Attachment : AdditionalColorTextures)
    {
        if (!Attachment.IsValid() || !Attachment->GetRHITextureView())
            return false;
        Desc.ColorAttachments.Add(Attachment->GetRHITextureView());
    }
    Desc.DepthStencilAttachment = DepthTexture.GetRHITextureView();
    Desc.Width = Width;
    Desc.Height = Height;
    Desc.DebugName = "RenderCoreOffscreenFramebuffer";
    Framebuffer = Device->CreateFramebuffer(Desc);
    return Framebuffer.IsValid() && Framebuffer->IsValid();
}

IRHITextureView* FRenderTargetResource::AcquireColorAttachment(FRenderPass&)
{
    return bFrameActive ? AcquiredColorImage : nullptr;
}

IRHIFramebuffer* FRenderTargetResource::FindOrCreateWindowFramebuffer(
    IRHITextureView* ColorImage,
    uint32_t ImageIndex,
    const char* InDebugName)
{
    if (!bWindowTarget || !Device || !ColorImage)
        return nullptr;

    IRHITextureView* DepthView = DepthTexture.GetRHITextureView();
    for (FWindowFramebufferCacheEntry& Entry : WindowFramebuffers)
    {
        if (Entry.ImageIndex == ImageIndex
            && Entry.ColorImage == ColorImage
            && Entry.DepthView == DepthView)
        {
            return Entry.Framebuffer.IsValid() && Entry.Framebuffer->IsValid()
                ? Entry.Framebuffer.Get() : nullptr;
        }
    }

    FRHIFramebufferDesc Desc;
    Desc.ColorAttachments.Add(ColorImage);
    Desc.DepthStencilAttachment = DepthView;
    Desc.Width = Width;
    Desc.Height = Height;
    Desc.DebugName = InDebugName ? InDebugName : "WindowFramebuffer";

    TUniquePtr<IRHIFramebuffer> NewFramebuffer = Device->CreateFramebuffer(Desc);
    if (!NewFramebuffer.IsValid() || !NewFramebuffer->IsValid())
        return nullptr;

    FWindowFramebufferCacheEntry& Entry = WindowFramebuffers.Emplace();
    Entry.ImageIndex = ImageIndex;
    Entry.ColorImage = ColorImage;
    Entry.DepthView = DepthView;
    Entry.Framebuffer = eastl::move(NewFramebuffer);
    return Entry.Framebuffer.Get();
}

bool FRenderTargetResource::BeginFrame()
{
    if (!bWindowTarget)
        return IsValid();
    if (bFrameActive && !EndFrame())
        return false;
    if (!SwapChain.IsValid() || !GraphicsQueue
        || WindowFrameResources.Num() != static_cast<int32_t>(WindowFrameResourceCount))
        return false;

    const bool bCaptureFramePerformance =
        (++PerformanceDiagnosticFrame % 120u) == 1u;
    const double FrameStartSeconds =
        bCaptureFramePerformance ? FPlatformTime::Seconds() : 0.0;

    ActiveWindowFrameIndex = NextWindowFrameIndex;
    NextWindowFrameIndex = (NextWindowFrameIndex + 1) % WindowFrameResourceCount;
    FWindowFrameResources& Frame = GetActiveWindowFrameResources();
    const double FrameFenceWaitStartSeconds =
        bCaptureFramePerformance ? FPlatformTime::Seconds() : 0.0;
    const bool bFrameFenceReady = !Frame.FenceValue
        || RHIIsSuccess(Frame.Fence->Wait(Frame.FenceValue, UINT64_MAX));
    const double FrameFenceWaitMilliseconds = bCaptureFramePerformance
        ? (FPlatformTime::Seconds() - FrameFenceWaitStartSeconds) * 1000.0 : 0.0;
    if (!bFrameFenceReady)
        return false;

    IRHITextureView* Image = nullptr;
    IRHIFence* AcquireFence = nullptr;
    const double AcquireStartSeconds =
        bCaptureFramePerformance ? FPlatformTime::Seconds() : 0.0;
    const ERHIResult AcquireResult =
        SwapChain->AcquireNextImage(Image, AcquireFence, UINT64_MAX);
    const double AcquireMilliseconds = bCaptureFramePerformance
        ? (FPlatformTime::Seconds() - AcquireStartSeconds) * 1000.0 : 0.0;
    if (!RHIIsSuccess(AcquireResult) || !Image || !AcquireFence)
        return false;

    const uint32_t ImageIndex = SwapChain->GetCurrentImageIndex();
    while (ImageIndex >= static_cast<uint32_t>(SwapChainImageStates.Num()))
        SwapChainImageStates.Add(ERHIResourceState::Undefined);

    AcquiredColorImage = Image;
    AcquiredImageFence = AcquireFence;
    bAcquireFenceConsumed = false;
    AcquiredImageIndex = ImageIndex;
    AcquiredColorState = SwapChainImageStates[static_cast<int32_t>(ImageIndex)];
    bHasActiveWindowFrame = true;
    bFrameActive = true;
    if (bCaptureFramePerformance)
    {
        FDashboardWindowTelemetry Metrics;
        Metrics.Frame = PerformanceDiagnosticFrame;
        Metrics.FenceWaitMilliseconds = FrameFenceWaitMilliseconds;
        Metrics.AcquireMilliseconds = AcquireMilliseconds;
        Metrics.TotalMilliseconds = (FPlatformTime::Seconds() - FrameStartSeconds) * 1000.0;
        FConsoleDashboard::Get().PublishWindowTelemetry(Metrics);
    }
    return true;
}

bool FRenderTargetResource::EndFrame()
{
    if (!bWindowTarget)
        return true;
    if (!bFrameActive || !bHasActiveWindowFrame || !AcquiredColorImage || !GraphicsQueue)
        return false;

    FWindowFrameResources& Frame = GetActiveWindowFrameResources();
    if (!Frame.Allocator->Reset() || !Frame.CommandList->Begin())
        return false;

    if (AcquiredColorState != ERHIResourceState::Present)
    {
        FRHIResourceBarrierDesc PresentBarrier;
        PresentBarrier.Resource = AcquiredColorImage;
        PresentBarrier.Before = AcquiredColorState;
        PresentBarrier.After = ERHIResourceState::Present;
        if (!Frame.CommandList->ResourceBarrier(&PresentBarrier, 1))
        {
            Frame.CommandList->End();
            return false;
        }
    }

    if (!Frame.CommandList->End())
        return false;

    FRHIQueueSubmitDesc SubmitDesc;
    SubmitDesc.CommandLists.Add(Frame.CommandList.Get());

    // A frame may end without a render pass (for example, when a viewport has
    // no drawable content). Ensure the binary acquire semaphore is still waited
    // exactly once so the swap chain can safely retire and reuse its ring slot.
    const bool bNeedsAcquireWait = !bAcquireFenceConsumed;
    if (bNeedsAcquireWait)
    {
        if (!AcquiredImageFence)
            return false;
        FRHIQueueFencePoint AcquireWait;
        AcquireWait.Fence = AcquiredImageFence;
        AcquireWait.Value = 0;
        SubmitDesc.Waits.Add(AcquireWait);
    }

    FRHIQueueFencePoint Signal;
    Signal.Fence = Frame.Fence.Get();
    Signal.Value = Frame.FenceValue + 1;
    SubmitDesc.Signals.Add(Signal);
    if (!RHIIsSuccess(GraphicsQueue->Submit(SubmitDesc)))
        return false;

    if (bNeedsAcquireWait)
        bAcquireFenceConsumed = true;
    Frame.FenceValue = Signal.Value;
    SwapChainImageStates[static_cast<int32_t>(AcquiredImageIndex)] = ERHIResourceState::Present;
    AcquiredColorState = ERHIResourceState::Present;

    FRHIQueueFencePoint WaitPoint;
    WaitPoint.Fence = Frame.Fence.Get();
    WaitPoint.Value = Frame.FenceValue;
    const ERHIResult PresentResult = SwapChain->Present(&WaitPoint, 1);

    bFrameActive = false;
    bHasActiveWindowFrame = false;
    AcquiredColorImage = nullptr;
    AcquiredImageFence = nullptr;
    bAcquireFenceConsumed = false;
    AcquiredImageIndex = 0;
    return RHIIsSuccess(PresentResult);
}

void FRenderTargetResource::Destroy()
{
    if (bFrameActive)
        EndFrame();
    if (Device && Device->IsInitialized())
        Device->WaitIdle();
    PrimaryPass.Reset();
    // Destroy framebuffers before swapchain images or depth views they reference.
    WindowFramebuffers.Empty();
    Framebuffer.Reset();
    SwapChain.Reset();
    Surface.Reset();
    ColorTexture.Destroy();
    AdditionalColorTextures.Empty();
    AdditionalColorFormats.Empty();
    AdditionalColorStates.Empty();
    DepthTexture.Destroy();
    WindowFrameResources.Empty();
    NextWindowFrameIndex = 0;
    ActiveWindowFrameIndex = 0;
    bHasActiveWindowFrame = false;
    GraphicsQueue = nullptr;
    AcquiredColorImage = nullptr;
    AcquiredImageFence = nullptr;
    bAcquireFenceConsumed = false;
    AcquiredImageIndex = 0;
    AcquiredColorState = ERHIResourceState::Undefined;
    SwapChainImageStates.Empty();
    bFrameActive = false;
    RenderDevice = nullptr;
    Device = nullptr;
    Width = Height = 0;
    bWindowTarget = false;
    bColorStorage = false;
    bSampleableDepth = false;
    ColorFormat = ERHIFormat::BGRA8Unorm;
    DepthFormat = ERHIFormat::D24S8;
    ColorState = ERHIResourceState::Undefined;
    DepthState = ERHIResourceState::Undefined;
}
bool FRenderTargetResource::IsValid() const
{
    if (!Device || !PrimaryPass.IsValid() || !Width || !Height)
        return false;
    return bWindowTarget ? (Surface.IsValid() && SwapChain.IsValid() && SwapChain->IsValid())
        : (Framebuffer.IsValid() && (ColorTexture.IsValid()
            || !AdditionalColorTextures.IsEmpty() || DepthTexture.IsValid()));
}
bool FRenderTargetResource::GetColorAttachmentDesc(
    uint32_t Attachment, FTextureDesc& OutDesc) const
{
    if (!IsValid() || Attachment >= GetNumColorAttachments())
        return false;
    if (const FTexture* ExistingTexture = GetColorTexture(Attachment))
    {
        OutDesc = ExistingTexture->GetDesc();
        return OutDesc.IsValid();
    }

    // Window swapchain color attachments do not have FTexture wrappers.
    OutDesc = FTextureDesc{};
    OutDesc.Width = Width;
    OutDesc.Height = Height;
    OutDesc.bRenderTarget = true;
    switch (GetColorFormat(Attachment))
    {
    case ERHIFormat::BGRA8Unorm: OutDesc.Format = EPixelFormat::BGRA8; break;
    case ERHIFormat::RGBA8Unorm: OutDesc.Format = EPixelFormat::RGBA8; break;
    case ERHIFormat::RGBA8Srgb: OutDesc.Format = EPixelFormat::RGBA8Srgb; break;
    case ERHIFormat::RGBA16Float: OutDesc.Format = EPixelFormat::RGBA16Float; break;
    case ERHIFormat::RGBA32Float: OutDesc.Format = EPixelFormat::RGBA32Float; break;
    default: OutDesc.Format = EPixelFormat::Unknown; break;
    }
    return OutDesc.IsValid();
}

float FRenderTargetResource::GetAspectRatio() const
{
    return Height ? static_cast<float>(Width) / static_cast<float>(Height) : 0.0f;
}
bool FRenderTargetResource::Resize(uint32_t InWidth, uint32_t InHeight)
{
    if (!Device || !InWidth || !InHeight)
        return false;
    if (bWindowTarget)
    {
        if (bFrameActive && !EndFrame())
            return false;
        Device->WaitIdle();
        // Framebuffers reference the old swapchain images and depth view.
        WindowFramebuffers.Empty();
        if (!SwapChain.IsValid() || !RHIIsSuccess(SwapChain->Resize(InWidth, InHeight)))
            return false;
        ColorFormat = SwapChain->GetDesc().ColorFormat;
        Width = InWidth; Height = InHeight;
        SwapChainImageStates.Empty();
        for (uint32_t Index = 0; Index < SwapChain->GetDesc().BufferCount; ++Index)
            SwapChainImageStates.Add(ERHIResourceState::Undefined);
        AcquiredColorState = ERHIResourceState::Undefined;
        DepthState = ERHIResourceState::Undefined;
        if (!CreateDepthAttachment())
            return false;
        return true;
    }

    // Offscreen attachments may still be sampled by a later composition pass.
    // Wait for the graphics queue before replacing the backing images.
    Device->WaitIdle();
    Width = InWidth; Height = InHeight;
    ColorTexture.Destroy();
    AdditionalColorTextures.Empty();
    DepthTexture.Destroy();
    Framebuffer.Reset();
    ColorState = ERHIResourceState::Undefined;
    AdditionalColorStates.SetNum(AdditionalColorFormats.Num());
    for (ERHIResourceState& State : AdditionalColorStates)
        State = ERHIResourceState::Undefined;
    DepthState = ERHIResourceState::Undefined;
    return RecreateOffscreenAttachments();
}
TUniquePtr<FRenderPass> FRenderTargetResource::CreatePass(const char* InDebugName)
{
    if (!Device || !Device->IsInitialized())
        return TUniquePtr<FRenderPass>();
    TUniquePtr<FRenderPass> Pass(new FRenderPass(*Device, *this, InDebugName));
    if (!Pass.IsValid() || !Pass->IsValid())
        return TUniquePtr<FRenderPass>();
    return Pass;
}
void FRenderTargetResource::Clear()
{
    if (!IsValid() || !PrimaryPass.IsValid())
        return;
    const bool bOwnFrame = bWindowTarget && !bFrameActive;
    if (bOwnFrame && !BeginFrame())
        return;
    PrimaryPass->SetClearColor(ClearColor);
    PrimaryPass->Begin(*this, GetRect());
    PrimaryPass->End();
    if (bOwnFrame)
        EndFrame();
}
