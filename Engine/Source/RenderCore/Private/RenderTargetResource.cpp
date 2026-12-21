#include "RenderCore/RenderTargetResource.h"

#include "Core.h"
#include "RenderCore/GPUResources.h"
#include "RenderStateConversions.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace
{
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

    bool IsUsableDepthFormat(IRHIDevice& Device, ERHIFormat Format)
    {
        const FRHIFormatCapabilities Caps = Device.GetFormatCapabilities(Format);
        return Caps.bIsKnown && Caps.bDepthStencil && Caps.bSampled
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
bool FRenderPass::CreateFramebufferForPass()
{
    if (!Target || !Device)
        return false;
    GetActiveFrameResources().TransientFramebuffer.Reset();
    if (!Target->IsWindowTarget())
        return Target->Framebuffer.IsValid();

    AcquiredColorImage = Target->AcquireColorAttachment(*this);
    if (!AcquiredColorImage)
        return false;

    FRHIFramebufferDesc Desc;
    Desc.ColorAttachments.Add(AcquiredColorImage);
    if (Target->DepthTexture.GetRHITextureView())
        Desc.DepthStencilAttachment = Target->DepthTexture.GetRHITextureView();
    Desc.Width = Target->GetWidth();
    Desc.Height = Target->GetHeight();
    Desc.DebugName = DebugName ? DebugName : "WindowFramebuffer";
    GetActiveFrameResources().TransientFramebuffer = Device->CreateFramebuffer(Desc);
    return GetActiveFrameResources().TransientFramebuffer.IsValid()
        && GetActiveFrameResources().TransientFramebuffer->IsValid();
}
bool FRenderPass::Begin(FRenderTargetResource& InTarget, const FIntRect& Viewport, bool bClear)
{
    if (!IsValid())
        return false;
    if (InTarget.IsWindowTarget() && !InTarget.bFrameActive)
        return false;
    if (bRecording && !End())
        return false;

    ActiveFrameIndex = NextFrameIndex;
    NextFrameIndex = (NextFrameIndex + 1) % FrameResourceCount;
    FFrameResources& Frame = GetActiveFrameResources();
    if (Frame.FenceValue && !RHIIsSuccess(Frame.Fence->Wait(Frame.FenceValue, UINT64_MAX)))
        return false;

    Frame.ProgramBindingCaches.Empty();
    Frame.ActiveUniformSlices.Empty();
    ActiveUniformShadow.clear();
    ActiveUniformShadowProgram = nullptr;
    for (FFrameResources::FUniformUploadBlock& Block : Frame.UniformUploadBlocks)
        Block.Offset = 0;
    Frame.ActiveUniformUploadBlockIndex = 0;
    Frame.RetainedVertexBuffers.Empty();
    Frame.RetainedIndexBuffers.Empty();
    Frame.RetainedTextures.Empty();
    Frame.RetainedPrograms.Empty();
    Frame.TransientFramebuffer.Reset();
    if (!Frame.Allocator->Reset())
        return false;

    Target = &InTarget;
    bWindowPass = Target->IsWindowTarget();
    if (!CreateFramebufferForPass() || !Frame.CommandList->Begin())
        return false;
    bHasActiveFrame = true;

    TArray<FRHIResourceBarrierDesc> BeginBarriers;
    FRHIResourceBarrierDesc ColorBegin;
    ColorBegin.Resource = bWindowPass ? static_cast<IRHIResource*>(AcquiredColorImage)
        : static_cast<IRHIResource*>(Target->ColorTexture.GetRHITextureView());
    ColorBegin.Before = bWindowPass ? Target->AcquiredColorState : Target->ColorState;
    ColorBegin.After = ERHIResourceState::RenderTarget;
    if (ColorBegin.Resource && ColorBegin.Before != ColorBegin.After)
        BeginBarriers.Add(ColorBegin);

    if (IRHITextureView* DepthView = Target->DepthTexture.GetRHITextureView())
    {
        FRHIResourceBarrierDesc DepthBegin;
        DepthBegin.Resource = DepthView;
        DepthBegin.Before = Target->DepthState;
        DepthBegin.After = ERHIResourceState::DepthWrite;
        if (DepthBegin.Before != DepthBegin.After)
            BeginBarriers.Add(DepthBegin);
    }

    if (!BeginBarriers.IsEmpty()
        && !Frame.CommandList->ResourceBarrier(BeginBarriers.GetData(), static_cast<uint32_t>(BeginBarriers.Num())))
    {
        Frame.CommandList->End();
        bHasActiveFrame = false;
        return false;
    }

    FRHIRenderPassDesc Desc;
    Desc.Framebuffer = bWindowPass ? Frame.TransientFramebuffer.Get() : Target->Framebuffer.Get();
    Desc.RenderArea = FRHIRect(Viewport.Min.X, Viewport.Min.Y,
        static_cast<uint32_t>(Viewport.Width()), static_cast<uint32_t>(Viewport.Height()));
    FRHIColorAttachmentOps ColorOps;
    ColorOps.LoadOp = bClear ? ERHIAttachmentLoadOp::Clear : ERHIAttachmentLoadOp::Load;
    ColorOps.StoreOp = ERHIAttachmentStoreOp::Store;
    ColorOps.ClearValue = ClearColor;
    Desc.ColorAttachments.Add(ColorOps);
    Desc.DepthStencil.DepthLoadOp = ERHIAttachmentLoadOp::Clear;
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
    CurrentPipeline = nullptr;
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

void FRenderPass::BindVertexBuffer(FVertexBuffer& Buffer)
{
    if (!bRecording || !Buffer.IsValid())
        return;
    CurrentVertexBuffer = &Buffer;
    FRHIBufferView View = Buffer.GetView();
    GetActiveFrameResources().CommandList->SetVertexBuffers(0, &View, 1);
}
void FRenderPass::BindProgram(FShaderProgram& Program)
{
    if (!bRecording)
        return;

    CurrentProgram = nullptr;
    CurrentPipeline = nullptr;
    CurrentBoundTextureSlots.Empty();
    ActiveUniformShadow.clear();
    ActiveUniformShadowProgram = nullptr;
    GetActiveFrameResources().ActiveUniformSlices.Empty();
    if (Program.IsCompute() || !Program.IsValid() || !CurrentVertexBuffer)
        return;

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
    const FRHIVertexLayout NativeLayout = RenderCoreStateConversion::ToRHI(Layout);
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
        Desc.ColorFormats.Add(Target->GetColorFormat());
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
            return;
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
    if (!CurrentPipeline || !GetActiveFrameResources().CommandList->SetGraphicsPipeline(*CurrentPipeline))
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Failed to bind graphics pipeline for '{}'.",
            Program.GetParameters().IsEmpty() ? "<unknown>" : Program.GetParameters()[0].Name.CStr());
        CurrentPipeline = nullptr;
        return;
    }

    CurrentProgram = &Program;
    CurrentBoundTextureSlots.Empty();
    if (!AllocateUniformSlices(Program))
    {
        CurrentProgram = nullptr;
        CurrentPipeline = nullptr;
    }
}
void FRenderPass::BindProgram(const TSharedPtr<FShaderProgram>& Program)
{
    if (!bRecording)
        return;
    if (!Program.IsValid())
    {
        CurrentProgram = nullptr;
        CurrentPipeline = nullptr;
        CurrentBoundTextureSlots.Empty();
        ActiveUniformShadow.clear();
        ActiveUniformShadowProgram = nullptr;
        if (bHasActiveFrame)
            GetActiveFrameResources().ActiveUniformSlices.Empty();
        return;
    }

    BindProgram(*Program);
    if (CurrentProgram == Program.Get())
        RetainProgram(Program);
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

void FRenderPass::BindIndexBuffer(FIndexBuffer& Buffer)
{
    if (!bRecording || !Buffer.IsValid())
        return;
    GetActiveFrameResources().CommandList->SetIndexBuffer(Buffer.GetView(),
        Buffer.GetDesc().b32BitIndices ? ERHIIndexFormat::UInt32 : ERHIIndexFormat::UInt16);
}

void FRenderPass::BindVertexBuffer(const TSharedPtr<FVertexBuffer>& Buffer)
{
    if (!Buffer.IsValid() || !Buffer->IsValid() || !bRecording)
        return;
    BindVertexBuffer(*Buffer);
    if (CurrentVertexBuffer != Buffer.Get())
        return;

    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FVertexBuffer>& Retained : Frame.RetainedVertexBuffers)
        if (Retained.Get() == Buffer.Get())
            return;
    Frame.RetainedVertexBuffers.Add(Buffer);
}

void FRenderPass::BindIndexBuffer(const TSharedPtr<FIndexBuffer>& Buffer)
{
    if (!Buffer.IsValid() || !Buffer->IsValid() || !bRecording)
        return;
    BindIndexBuffer(*Buffer);

    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FIndexBuffer>& Retained : Frame.RetainedIndexBuffers)
        if (Retained.Get() == Buffer.Get())
            return;
    Frame.RetainedIndexBuffers.Add(Buffer);
}

void FRenderPass::BindTexture(
    uint8_t Stage, const FShaderUniform& Sampler, const TSharedPtr<FTexture>& Texture)
{
    if (!Texture.IsValid() || !Texture->IsValid() || !bRecording)
        return;

    BindTexture(Stage, Sampler, *Texture);
    FFrameResources& Frame = GetActiveFrameResources();
    for (const TSharedPtr<FTexture>& Retained : Frame.RetainedTextures)
        if (Retained.Get() == Texture.Get())
            return;
    Frame.RetainedTextures.Add(Texture);
}

bool FRenderPass::BeginDrawUniforms(bool bPreservePreviousValues)
{
    if (!bRecording || !CurrentProgram || !CurrentProgram->IsValid())
        return false;

    if (!AllocateUniformSlices(*CurrentProgram, bPreservePreviousValues))
    {
        CurrentProgram = nullptr;
        CurrentPipeline = nullptr;
        ActiveUniformShadow.clear();
        ActiveUniformShadowProgram = nullptr;
        return false;
    }
    return true;
}

bool FRenderPass::AllocateUniformSlices(FShaderProgram& Program, bool bPreservePreviousValues)
{
    FFrameResources& Frame = GetActiveFrameResources();
    Frame.ActiveUniformSlices.Empty();
    if (Program.UniformBuffers.IsEmpty())
    {
        ActiveUniformShadow.clear();
        ActiveUniformShadowProgram = &Program;
        return true;
    }

    const bool bCanPreserve =
        bPreservePreviousValues
        && ActiveUniformShadowProgram == &Program
        && ActiveUniformShadow.size() == Program.UniformBuffers.Num();

    const uint64_t Alignment = std::max(
        1u, Device->GetCapabilities().ConstantBufferOffsetAlignment);
    const uint64_t MaxBufferSize = Device->GetCapabilities().MaxBufferSize;
    const uint64_t CapacityLimit = MaxBufferSize != 0
        ? std::min(MaxBufferSize, static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
        : static_cast<uint64_t>(std::numeric_limits<uint32_t>::max());

    const auto BuildSlices = [&](uint64_t BaseOffset,
        uint64_t& OutEnd,
        TArray<FUniformBindingSlice>& OutSlices)
    {
        OutSlices.Empty();
        uint64_t Cursor = BaseOffset;
        for (const FShaderProgram::FUniformBuffer& Buffer : Program.UniformBuffers)
        {
            if (Buffer.Size == 0
                || Cursor > std::numeric_limits<uint64_t>::max() - (Alignment - 1))
                return false;

            const uint64_t Offset = ((Cursor + Alignment - 1) / Alignment) * Alignment;
            const uint64_t AllocationSize =
                ((static_cast<uint64_t>(Buffer.Size) + Alignment - 1) / Alignment) * Alignment;
            if (AllocationSize > std::numeric_limits<uint64_t>::max() - Offset)
                return false;

            FUniformBindingSlice& Slice = OutSlices.Emplace();
            Slice.Program = &Program;
            Slice.RegisterSpace = Buffer.RegisterSpace;
            Slice.Binding = Buffer.Binding;
            Slice.Offset = Offset;
            Slice.Size = Buffer.Size;
            Cursor = Offset + AllocationSize;
        }

        if (Cursor > CapacityLimit)
            return false;
        OutEnd = Cursor;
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
                return false;

            uint64_t NewOffset = 0;
            ScratchUniformSlices.Empty();
            if (BuildSlices(Block.Offset, NewOffset, ScratchUniformSlices)
                && NewOffset <= Block.Capacity)
            {
                std::vector<std::vector<uint8_t>> NewShadow(
                    static_cast<size_t>(ScratchUniformSlices.Num()));
                for (int32_t Index = 0; Index < ScratchUniformSlices.Num(); ++Index)
                {
                    FUniformBindingSlice& Slice = ScratchUniformSlices[Index];
                    const uint64_t AllocationSize =
                        ((Slice.Size + Alignment - 1) / Alignment) * Alignment;
                    if (AllocationSize > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
                        return false;

                    std::vector<uint8_t>& Shadow = NewShadow[static_cast<size_t>(Index)];
                    Shadow.assign(static_cast<size_t>(AllocationSize), uint8_t{0});
                    if (bCanPreserve)
                    {
                        const std::vector<uint8_t>& Previous =
                            ActiveUniformShadow[static_cast<size_t>(Index)];
                        if (Previous.size() == static_cast<size_t>(Slice.Size))
                            std::copy_n(Previous.data(), Slice.Size, Shadow.data());
                    }
                    if (!Block.Buffer->Update(Slice.Offset, Shadow.data(), AllocationSize))
                        return false;
                    Shadow.resize(static_cast<size_t>(Slice.Size));
                    Slice.Buffer = Block.Buffer.Get();
                }

                for (const FUniformBindingSlice& Slice : ScratchUniformSlices)
                    Frame.ActiveUniformSlices.Add(Slice);
                ActiveUniformShadow = std::move(NewShadow);
                ActiveUniformShadowProgram = &Program;
                Block.Offset = NewOffset;
                Frame.ActiveUniformUploadBlockIndex = BlockIndex;
                return true;
            }

            ++BlockIndex;
            continue;
        }

        uint64_t RequiredSize = 0;
        ScratchUniformSlices.Empty();
        if (!BuildSlices(0, RequiredSize, ScratchUniformSlices))
            return false;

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
            return false;

        const uint32_t NewBlockIndex = static_cast<uint32_t>(Frame.UniformUploadBlocks.Num());
        FFrameResources::FUniformUploadBlock& NewBlock = Frame.UniformUploadBlocks.Emplace();
        NewBlock.Buffer = eastl::move(NewBuffer);
        NewBlock.Capacity = NewCapacity;
        NewBlock.Offset = 0;
        // Retry the just-created block through the same checked allocation path.
    }
}

bool FRenderPass::WriteUniformData(
    const FShaderProgram& Program,
    uint32_t RegisterSpace,
    uint32_t Binding,
    uint32_t Offset,
    const void* Data,
    uint64_t Size)
{
    if (!Data || Size == 0 || CurrentProgram != &Program)
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    for (int32_t Index = 0; Index < Frame.ActiveUniformSlices.Num(); ++Index)
    {
        const FUniformBindingSlice& Slice = Frame.ActiveUniformSlices[Index];
        if (Slice.Program != &Program
            || Slice.RegisterSpace != RegisterSpace
            || Slice.Binding != Binding)
            continue;
        if (!Slice.Buffer || Offset > Slice.Size || Size > Slice.Size - Offset)
            return false;
        if (!Slice.Buffer->Update(Slice.Offset + Offset, Data, Size))
            return false;
        if (ActiveUniformShadowProgram == &Program
            && Index < static_cast<int32_t>(ActiveUniformShadow.size()))
        {
            std::vector<uint8_t>& Shadow = ActiveUniformShadow[static_cast<size_t>(Index)];
            if (Offset + Size <= Shadow.size())
                std::copy_n(static_cast<const uint8_t*>(Data), static_cast<size_t>(Size),
                    Shadow.data() + Offset);
        }
        return true;
    }
    return false;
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

bool FRenderPass::RefreshProgramBindings(FShaderProgram& Program)
{
    if (!bRecording || CurrentProgram != &Program)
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
    ScratchDynamicOffsets.Empty();
    for (const FUniformBindingSlice& Slice : Frame.ActiveUniformSlices)
    {
        if (Slice.Program == &Program)
        {
            FRHIBindingOffset& Offset = ScratchDynamicOffsets.Emplace();
            Offset.RegisterSpace = Slice.RegisterSpace;
            Offset.Binding = Slice.Binding;
            Offset.Offset = Slice.Offset;
        }
    }
    IRHIBuffer* DynamicUniformBuffer = Frame.ActiveUniformSlices.IsEmpty()
        ? nullptr : Frame.ActiveUniformSlices[0].Buffer;
    const uint64_t ResourceGeneration = Program.GetResourceGeneration();
    FFrameResources::FProgramBindingCache* Cache = nullptr;
    for (FFrameResources::FProgramBindingCache& Candidate : Frame.ProgramBindingCaches)
    {
        if (Candidate.Program == &Program
            && Candidate.ResourceGeneration == ResourceGeneration
            && Candidate.DynamicUniformBuffer == DynamicUniformBuffer)
        {
            Cache = &Candidate;
            break;
        }
    }

    if (!Cache)
    {
        const int32_t CacheIndex = Frame.ProgramBindingCaches.Num();
        FFrameResources::FProgramBindingCache& NewCache = Frame.ProgramBindingCaches.Emplace();
        NewCache.Program = &Program;
        NewCache.ResourceGeneration = ResourceGeneration;
        NewCache.DynamicUniformBuffer = DynamicUniformBuffer;
        NewCache.BindingSets = Program.CreateBindingSets(*Device, DynamicUniformBuffer);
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
void FRenderPass::BindTexture(uint8_t, const FShaderUniform& Sampler, FTexture& Texture)
{
    if (CurrentProgram && Sampler.IsValid())
        CurrentProgram->BindTexture(*this, Sampler.GetDesc().Name.CStr(), Texture);
}
bool FRenderPass::SetUniform(const FShaderUniform& Uniform, const void* Data, uint16_t Count)
{
    return CurrentProgram && Uniform.IsValid()
        && CurrentProgram->SetUniform(*this, Uniform.GetDesc().Name.CStr(), Data, Count);
}
bool FRenderPass::Draw(uint32_t VertexCount, uint32_t FirstVertex)
{
    return bRecording && CurrentProgram && CurrentPipeline && VertexCount
        && RefreshProgramBindings(*CurrentProgram)
        && GetActiveFrameResources().CommandList->Draw(VertexCount, 1, FirstVertex, 0);
}
bool FRenderPass::DrawIndexed(uint32_t IndexCount, uint32_t FirstIndex)
{
    return bRecording && CurrentProgram && CurrentPipeline && IndexCount
        && RefreshProgramBindings(*CurrentProgram)
        && GetActiveFrameResources().CommandList->DrawIndexed(IndexCount, 1, FirstIndex, 0, 0);
}
bool FRenderPass::Submit()
{
    if (!Queue || !bHasActiveFrame)
        return false;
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
    FRHIQueueFencePoint Signal;
    FFrameResources& Frame = GetActiveFrameResources();
    Signal.Fence = Frame.Fence.Get();
    Signal.Value = Frame.FenceValue + 1;
    Desc.Signals.Add(Signal);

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

    if (!RHIIsSuccess(Queue->Submit(Desc)))
        return false;
    if (bNeedsAcquireWait)
        Target->bAcquireFenceConsumed = true;
    Frame.FenceValue = Signal.Value;
    if (RetirementFence && RetirementValue != 0)
        RenderDevice->CommitGraphicsRetirementValue(RetirementValue);
    return true;
}
bool FRenderPass::End()
{
    if (!bRecording || !bHasActiveFrame)
        return false;

    FFrameResources& Frame = GetActiveFrameResources();
    const bool bRenderPassEnded = Frame.CommandList->EndRenderPass();

    TArray<FRHIResourceBarrierDesc> EndBarriers;
    if (!bWindowPass && Target && Target->ColorTexture.GetRHITextureView())
    {
        FRHIResourceBarrierDesc ColorEnd;
        ColorEnd.Resource = Target->ColorTexture.GetRHITextureView();
        ColorEnd.Before = ERHIResourceState::RenderTarget;
        ColorEnd.After = ERHIResourceState::ShaderResource;
        EndBarriers.Add(ColorEnd);
    }

    if (Target && Target->DepthTexture.GetRHITextureView())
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
    const bool bSubmitted = bCommandListEnded && bBarriersRecorded && Submit();

    if (bSubmitted)
    {
        if (bWindowPass)
            Target->AcquiredColorState = ERHIResourceState::RenderTarget;
        else if (Target->ColorTexture.GetRHITextureView())
            Target->ColorState = ERHIResourceState::ShaderResource;
        if (Target->DepthTexture.GetRHITextureView())
            Target->DepthState = ERHIResourceState::DepthRead;
    }
    else
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Failed to finish/submit render pass '{}' (renderPassEnded={}, barriersRecorded={}, commandListEnded={}).",
            DebugName ? DebugName : "<unnamed>",
            bRenderPassEnded, bBarriersRecorded, bCommandListEnded);
    }

    bRecording = false;
    CurrentProgram = nullptr;
    CurrentPipeline = nullptr;
    CurrentBoundTextureSlots.Empty();
    CurrentVertexBuffer = nullptr;
    AcquiredColorImage = nullptr;
    bHasActiveFrame = false;
    return bSubmitted;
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
    if (DepthFormat != ERHIFormat::Unknown && !IsUsableDepthFormat(*Device, DepthFormat))
    {
        const ERHIFormat PreferredDepthFormat = DepthFormat;
        DepthFormat = IsUsableDepthFormat(*Device, ERHIFormat::D32Float)
            ? ERHIFormat::D32Float
            : (IsUsableDepthFormat(*Device, ERHIFormat::D24S8)
                ? ERHIFormat::D24S8 : ERHIFormat::Unknown);
        if (DepthFormat == ERHIFormat::Unknown)
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Device supports no sampleable depth format; creating target without depth.");
        }
        else
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Requested depth format {} is unsupported; using {}.",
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

        if (DepthFormat != ERHIFormat::Unknown)
        {
            FTextureDesc DepthDesc;
            DepthDesc.Width = Width; DepthDesc.Height = Height; DepthDesc.Format = ToPixelFormat(DepthFormat);
            DepthDesc.bRenderTarget = true;
            if (!DepthTexture.Create(*RenderDevice, DepthDesc))
            {
                TELOS_LOG(LogCore, Error, "[RenderCore] Failed to create window depth texture (format={}, extent={}x{}).",
                    static_cast<uint32_t>(DepthDesc.Format), Width, Height);
                Destroy();
                return false;
            }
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

bool FRenderTargetResource::RecreateOffscreenAttachments()
{
    if (!Device)
        return false;

    FTextureDesc ColorDesc;
    ColorDesc.Width = Width; ColorDesc.Height = Height;
    ColorDesc.Format = ColorFormat == ERHIFormat::BGRA8Unorm ? EPixelFormat::BGRA8
        : (ColorFormat == ERHIFormat::RGBA8Srgb ? EPixelFormat::RGBA8Srgb
        : (ColorFormat == ERHIFormat::RGBA16Float ? EPixelFormat::RGBA16Float
        : (ColorFormat == ERHIFormat::RGBA32Float ? EPixelFormat::RGBA32Float : EPixelFormat::RGBA8)));
    ColorDesc.bRenderTarget = true;
    if (!ColorTexture.Create(*RenderDevice, ColorDesc))
        return false;

    if (DepthFormat != ERHIFormat::Unknown)
    {
        FTextureDesc DepthDesc;
        DepthDesc.Width = Width; DepthDesc.Height = Height;
        DepthDesc.Format = DepthFormat == ERHIFormat::D32Float ? EPixelFormat::D32Float : EPixelFormat::D24S8;
        DepthDesc.bRenderTarget = true;
        if (!DepthTexture.Create(*RenderDevice, DepthDesc))
            return false;
    }

    FRHIFramebufferDesc Desc;
    Desc.ColorAttachments.Add(ColorTexture.GetRHITextureView());
    Desc.DepthStencilAttachment = DepthTexture.GetRHITextureView();
    Desc.Width = Width; Desc.Height = Height;
    Desc.DebugName = "RenderCoreOffscreenFramebuffer";
    Framebuffer = Device->CreateFramebuffer(Desc);
    return Framebuffer.IsValid() && Framebuffer->IsValid();
}

IRHITextureView* FRenderTargetResource::AcquireColorAttachment(FRenderPass&)
{
    return bFrameActive ? AcquiredColorImage : nullptr;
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

    ActiveWindowFrameIndex = NextWindowFrameIndex;
    NextWindowFrameIndex = (NextWindowFrameIndex + 1) % WindowFrameResourceCount;
    FWindowFrameResources& Frame = GetActiveWindowFrameResources();
    if (Frame.FenceValue && !RHIIsSuccess(Frame.Fence->Wait(Frame.FenceValue, UINT64_MAX)))
        return false;

    IRHITextureView* Image = nullptr;
    IRHIFence* AcquireFence = nullptr;
    const ERHIResult AcquireResult =
        SwapChain->AcquireNextImage(Image, AcquireFence, UINT64_MAX);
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
    Framebuffer.Reset();
    SwapChain.Reset();
    Surface.Reset();
    ColorTexture.Destroy();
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
        : (Framebuffer.IsValid() && ColorTexture.IsValid());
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
        if (!SwapChain.IsValid() || !RHIIsSuccess(SwapChain->Resize(InWidth, InHeight)))
            return false;
        ColorFormat = SwapChain->GetDesc().ColorFormat;
        Width = InWidth; Height = InHeight;
        SwapChainImageStates.Empty();
        for (uint32_t Index = 0; Index < SwapChain->GetDesc().BufferCount; ++Index)
            SwapChainImageStates.Add(ERHIResourceState::Undefined);
        AcquiredColorState = ERHIResourceState::Undefined;
        DepthState = ERHIResourceState::Undefined;
        if (DepthFormat != ERHIFormat::Unknown)
        {
            DepthTexture.Destroy();
            FTextureDesc D;
            D.Width = Width; D.Height = Height;
            D.Format = DepthFormat == ERHIFormat::D32Float ? EPixelFormat::D32Float : EPixelFormat::D24S8;
            D.bRenderTarget = true;
            if (!DepthTexture.Create(*RenderDevice, D)) return false;
        }
        return true;
    }

    // Offscreen attachments may still be sampled by a later composition pass.
    // Wait for the graphics queue before replacing the backing images.
    Device->WaitIdle();
    Width = InWidth; Height = InHeight;
    ColorTexture.Destroy(); DepthTexture.Destroy(); Framebuffer.Reset();
    ColorState = ERHIResourceState::Undefined;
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
