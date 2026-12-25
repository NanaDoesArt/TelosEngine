#pragma once

#include "RHI/Types.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

class IRHIResource;
class IRHIBuffer;
class IRHITexture;
class IRHITextureView;
class IRHISampler;
class IRHIShaderModule;
class IRHIResourceLayout;
class IRHIBindingSet;
class IRHIGraphicsPipeline;
class IRHIComputePipeline;
class IRHIFramebuffer;
class IRHISurface;
class IRHICommandAllocator;
class IRHICommandList;
class IRHICommandQueue;
class IRHIFence;

// These are the engine-owned primitives for explicit command recording.
// They intentionally describe intent; NRI and LLGL objects remain private to adapters.

enum class ERHIResult : uint8_t
{
    Success,
    Suboptimal,
    Timeout,
    OutOfDate,
    SurfaceLost,
    DeviceLost,
    Unsupported,
    Failure
};

constexpr bool RHIIsSuccess(ERHIResult Result)
{
    return Result == ERHIResult::Success || Result == ERHIResult::Suboptimal;
}

enum class ERHICommandQueueType : uint8_t
{
    Graphics,
    Compute,
    Copy
};

enum class ERHIPrimitiveTopology : uint8_t
{
    PointList,
    LineList,
    LineStrip,
    TriangleList,
    TriangleStrip
};

enum class ERHIIndexFormat : uint8_t
{
    UInt16,
    UInt32
};

enum class ERHIResourceState : uint8_t
{
    Undefined,
    Common,
    VertexBuffer,
    IndexBuffer,
    ConstantBuffer,
    ShaderResource,
    UnorderedAccess,
    RenderTarget,
    DepthWrite,
    DepthRead,
    CopySource,
    CopyDestination,
    IndirectArgument,
    Present,
    // Host writes use a GENERAL-layout texture during NRI's host-memory upload path.
    HostWrite
};

enum class ERHIResourceBindingType : uint8_t
{
    ConstantBuffer,
    SampledTexture,
    Sampler,
    StorageBuffer,
    StorageTexture
};

// Buffer resources retain the shader-declared view shape. Typed formats are
// explicit because Vulkan requires a concrete format for typed buffer views.
enum class ERHIBufferViewType : uint8_t
{
    Unknown,
    Typed,
    Structured,
    ByteAddress
};

enum class ERHIBufferFormat : uint8_t
{
    Unknown,
    R32Float, RG32Float, RGB32Float, RGBA32Float,
    R32SInt, RG32SInt, RGB32SInt, RGBA32SInt,
    R32UInt, RG32UInt, RGB32UInt, RGBA32UInt
};

enum class ERHIAttachmentLoadOp : uint8_t
{
    Load,
    Clear,
    Discard
};

enum class ERHIAttachmentStoreOp : uint8_t
{
    Store,
    Discard
};

enum class ERHIFilter : uint8_t
{
    Nearest,
    Linear
};

enum class ERHIAddressMode : uint8_t
{
    Repeat,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder
};

enum class ERHIBufferUsageFlags : uint32_t
{
    None = 0,
    Vertex = 1u << 0,
    Index = 1u << 1,
    Constant = 1u << 2,
    Storage = 1u << 3,
    Indirect = 1u << 4,
    TransferSource = 1u << 5,
    TransferDestination = 1u << 6
};

constexpr ERHIBufferUsageFlags operator|(ERHIBufferUsageFlags A, ERHIBufferUsageFlags B)
{
    return static_cast<ERHIBufferUsageFlags>(
        static_cast<uint32_t>(A) | static_cast<uint32_t>(B));
}

constexpr ERHIBufferUsageFlags operator&(ERHIBufferUsageFlags A, ERHIBufferUsageFlags B)
{
    return static_cast<ERHIBufferUsageFlags>(
        static_cast<uint32_t>(A) & static_cast<uint32_t>(B));
}

constexpr bool RHIHasFlag(ERHIBufferUsageFlags Value, ERHIBufferUsageFlags Flag)
{
    return (Value & Flag) != ERHIBufferUsageFlags::None;
}

struct FRHIBufferCreateDesc
{
    uint64_t Size = 0;
    ERHIBufferUsageFlags Usage = ERHIBufferUsageFlags::None;
    // Host-visible buffers are upload memory. Readback buffers are a separate
    // allocation class and can be copied from the GPU then mapped for reading.
    bool bHostVisible = false;
    bool bHostReadable = false;
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return Size > 0 && Usage != ERHIBufferUsageFlags::None && !(bHostVisible && bHostReadable);
    }
};

enum class ERHIAccess : uint8_t
{
    Read,
    Write,
    ReadWrite
};

enum class ERHIVertexElement : uint8_t
{
    Position,
    Normal,
    Tangent,
    Bitangent,
    TexCoord0,
    TexCoord1,
    Color0,
    BlendIndices,
    BlendWeights
};

enum class ERHIVertexFormat : uint8_t
{
    Float1,
    Float2,
    Float3,
    Float4,
    UInt8x4,
    UNorm8x4,
    Int16x2,
    Int16x4,
    SNorm16x2,
    SNorm16x4,
    Float16x2,
    Float16x3,
    Float16x4,
    UNorm16x2,
    UNorm16x4,
    SNorm8x4
};

struct FRHIVertexAttribute
{
    ERHIVertexElement Element = ERHIVertexElement::Position;
    ERHIVertexFormat Format = ERHIVertexFormat::Float3;
    uint16_t Offset = 0;
};

struct FRHIVertexLayout
{
    static constexpr uint8_t MaxAttributes = 8;
    FRHIVertexAttribute Attributes[MaxAttributes]{};
    uint8_t AttributeCount = 0;
    uint16_t Stride = 0;

    bool IsValid() const
    {
        return Stride > 0 && AttributeCount > 0 && AttributeCount <= MaxAttributes;
    }
};

struct FRHIVertexBufferDesc : FRHIBufferCreateDesc
{
    FRHIVertexBufferDesc() { Usage = ERHIBufferUsageFlags::Vertex; }
    FRHIVertexLayout Layout;
};

struct FRHIIndexBufferDesc : FRHIBufferCreateDesc
{
    FRHIIndexBufferDesc() { Usage = ERHIBufferUsageFlags::Index; }
    bool b32BitIndices = false;
};

struct FRHIStorageBufferDesc : FRHIBufferCreateDesc
{
    FRHIStorageBufferDesc() { Usage = ERHIBufferUsageFlags::Storage; }
    ERHIAccess Access = ERHIAccess::ReadWrite;
    // Enables this storage buffer to be consumed by indirect draw/dispatch commands.
    bool bIndirectArguments = false;

    bool IsValid() const
    {
        return Size >= sizeof(uint32_t) && (Size % sizeof(uint32_t)) == 0
            && RHIHasFlag(Usage, ERHIBufferUsageFlags::Storage);
    }
};

struct FRHIBufferView
{
    IRHIBuffer* Buffer = nullptr;
    uint64_t Offset = 0;
    uint64_t Size = 0;
    uint32_t Stride = 0;

    bool IsValid() const;
};

struct FRHITextureViewDesc
{
    IRHITexture* Texture = nullptr;
    ERHIFormat Format = ERHIFormat::Unknown;
    uint32_t BaseMipLevel = 0;
    uint32_t MipLevelCount = 1;
    uint32_t BaseArrayLayer = 0;
    uint32_t ArrayLayerCount = 1;
    const char* DebugName = nullptr;

    bool IsValid() const;
};

struct FRHITextureRegion
{
    uint32_t MipLevel = 0;
    uint32_t ArrayLayer = 0;
    uint32_t X = 0;
    uint32_t Y = 0;
    uint32_t Z = 0;
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t Depth = 1;

    bool IsValid() const { return Width > 0 && Height > 0 && Depth > 0; }
};

struct FRHITextureDataLayout
{
    uint64_t BufferOffset = 0;
    uint32_t RowPitch = 0;
    uint32_t SlicePitch = 0;
};

struct FRHISamplerDesc
{
    ERHIFilter MinFilter = ERHIFilter::Linear;
    ERHIFilter MagFilter = ERHIFilter::Linear;
    ERHIFilter MipFilter = ERHIFilter::Linear;
    ERHIAddressMode AddressU = ERHIAddressMode::Repeat;
    ERHIAddressMode AddressV = ERHIAddressMode::Repeat;
    ERHIAddressMode AddressW = ERHIAddressMode::Repeat;
    float MinLod = 0.0f;
    float MaxLod = 1000.0f;
    float MaxAnisotropy = 1.0f;
    bool bComparison = false;
    ERHIDepthCompare CompareFunction = ERHIDepthCompare::LessEqual;
    const char* DebugName = nullptr;
};

struct FRHIShaderModuleDesc
{
    ERHIShaderStage Stage = ERHIShaderStage::Vertex;
    ERHIShaderBinaryFormat Format = ERHIShaderBinaryFormat::Unknown;
    const void* Code = nullptr;
    uint64_t CodeSize = 0;
    const char* EntryPoint = "main";
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return Format != ERHIShaderBinaryFormat::Unknown
            && Code != nullptr && CodeSize > 0
            && EntryPoint != nullptr && EntryPoint[0] != '\0';
    }
};

struct FRHIResourceBindingDesc
{
    FString Name;
    // Descriptor register space / descriptor set owning this binding. Binding is
    // the index within this space, matching HLSL/Slang register spaces and
    // explicit APIs' descriptor-set semantics.
    uint32_t RegisterSpace = 0;
    uint32_t Binding = 0;
    uint32_t BindingSlot = 0;
    ERHIResourceBindingType Type = ERHIResourceBindingType::ConstantBuffer;
    uint32_t StageMask = 0;
    uint32_t ArrayCount = 1;
    // Storage-buffer metadata comes from shader reflection and determines the
    // native descriptor/view type without changing the underlying buffer owner.
    ERHIBufferViewType BufferViewType = ERHIBufferViewType::Unknown;
    ERHIBufferFormat BufferFormat = ERHIBufferFormat::Unknown;
    uint32_t StructureStride = 0;
    ERHIAccess Access = ERHIAccess::ReadWrite;
    // Dynamic constant-buffer bindings keep the buffer descriptor stable while
    // the command list supplies a per-draw byte offset.
    bool bDynamicOffset = false;
};

// Backends whose shader language combines image and sampler resources use this
// reflection mapping to connect the logical pair to the generated shader name.
// Explicit APIs may ignore it and bind the two descriptor resources separately.
struct FRHICombinedSamplerDesc
{
    FString TextureName;
    FString SamplerName;
    FString CombinedName;
    uint32_t TextureBinding = 0;
    uint32_t SamplerBinding = 0;
};

// Layout binding numbers and stage visibility are derived from Slang reflection.
// A layout is immutable after creation.
enum class ERHIUniformScalarType : uint8_t
{
    Float,
    Double,
    Int,
    UInt,
    Bool
};

// Reflected individual uniforms retained alongside descriptor bindings. Backends
// with uniform-buffer support can use the buffer binding; legacy APIs such as
// OpenGL can lower these named values to their native uniform interface.
struct FRHIUniformDesc
{
    FString Name;
    uint32_t Binding = 0;
    uint32_t Offset = 0;
    uint32_t Size = 0;
    uint16_t ArrayCount = 1;
    ERHIUniformScalarType ScalarType = ERHIUniformScalarType::Float;
    uint8_t ComponentCount = 1;
    uint8_t RowCount = 1;
    uint8_t ColumnCount = 1;
    uint32_t StageMask = 0;
};

struct FRHIResourceLayoutDesc
{
    // One layout describes one descriptor register space. Backends map this
    // directly to their native descriptor-set / register-space identity rather
    // than inferring it from array position.
    uint32_t RegisterSpace = 0;
    TArray<FRHIResourceBindingDesc> Bindings;
    TArray<FRHICombinedSamplerDesc> CombinedSamplers;
    TArray<FRHIUniformDesc> Uniforms;
    FString DebugName;
};

struct FRHIBindingResource
{
    uint32_t RegisterSpace = 0;
    uint32_t Binding = 0;
    uint32_t ArrayElement = 0;
    IRHIBuffer* Buffer = nullptr;
    uint64_t BufferOffset = 0;
    uint64_t BufferSize = 0;
    IRHITextureView* Texture = nullptr;
    IRHISampler* Sampler = nullptr;
};

// Per-bind dynamic offsets are independent of the immutable binding-set
// description and may change between draws recorded into the same command list.
struct FRHIBindingOffset
{
    uint32_t RegisterSpace = 0;
    uint32_t Binding = 0;
    uint64_t Offset = 0;
};

// Resource pointers in a binding set are borrowed. Bound buffers, texture views,
// and samplers must remain alive until the binding set and all submitted work using
// it have completed.
struct FRHIBindingSetDesc
{
    IRHIResourceLayout* Layout = nullptr;
    TArray<FRHIBindingResource> Resources;
    const char* DebugName = nullptr;
};

struct FRHIVertexStreamDesc
{
    uint32_t Binding = 0;
    uint32_t Stride = 0;
    bool bPerInstance = false;
    uint32_t InstanceStepRate = 1;
};

struct FRHIVertexAttributeDesc
{
    ERHIVertexElement Element = ERHIVertexElement::Position;
    // Target shader input location (e.g. SPIR-V Location or GLSL location).
    uint32_t Location = 0;
    uint32_t Binding = 0;
    ERHIVertexFormat Format = ERHIVertexFormat::Float3;
    uint32_t Offset = 0;
};

struct FRHIGraphicsPipelineDesc
{
    IRHIShaderModule* VertexShader = nullptr;
    IRHIShaderModule* FragmentShader = nullptr;
    TArray<IRHIResourceLayout*> ResourceLayouts;
    TArray<FRHIVertexStreamDesc> VertexStreams;
    TArray<FRHIVertexAttributeDesc> VertexAttributes;
    ERHIPrimitiveTopology Topology = ERHIPrimitiveTopology::TriangleList;
    FRHIPipelineState State;
    TArray<ERHIFormat> ColorFormats;
    ERHIFormat DepthStencilFormat = ERHIFormat::Unknown;
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return VertexShader != nullptr && FragmentShader != nullptr
            && State.SampleCount > 0;
    }
};

struct FRHIComputePipelineDesc
{
    IRHIShaderModule* ComputeShader = nullptr;
    TArray<IRHIResourceLayout*> ResourceLayouts;
    const char* DebugName = nullptr;

    bool IsValid() const { return ComputeShader != nullptr; }
};

// Framebuffers borrow attachment views; they do not own their textures or views.
struct FRHIFramebufferDesc
{
    TArray<IRHITextureView*> ColorAttachments;
    IRHITextureView* DepthStencilAttachment = nullptr;
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint8_t SampleCount = 1;
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return Width > 0 && Height > 0 && SampleCount > 0
            && (!ColorAttachments.IsEmpty() || DepthStencilAttachment != nullptr);
    }
};

struct FRHISurfaceDesc
{
    FNativeWindowHandle Window;
    uint32_t Width = 0;
    uint32_t Height = 0;
    const char* DebugName = nullptr;

    bool IsValid() const { return Window.IsValid() && Width > 0 && Height > 0; }
};

struct FRHISwapChainDesc
{
    IRHISurface* Surface = nullptr;
    uint32_t Width = 0;
    uint32_t Height = 0;
    ERHIFormat ColorFormat = ERHIFormat::BGRA8Unorm;
    ERHIFormat DepthStencilFormat = ERHIFormat::D24S8;
    uint32_t BufferCount = 2;
    bool bVSync = false;
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return Surface != nullptr && Width > 0 && Height > 0 && BufferCount >= 2;
    }
};

struct FRHIColorAttachmentOps
{
    ERHIAttachmentLoadOp LoadOp = ERHIAttachmentLoadOp::Clear;
    ERHIAttachmentStoreOp StoreOp = ERHIAttachmentStoreOp::Store;
    FRHIColor ClearValue;
};

struct FRHIDepthStencilAttachmentOps
{
    ERHIAttachmentLoadOp DepthLoadOp = ERHIAttachmentLoadOp::Clear;
    ERHIAttachmentStoreOp DepthStoreOp = ERHIAttachmentStoreOp::Store;
    ERHIAttachmentLoadOp StencilLoadOp = ERHIAttachmentLoadOp::Discard;
    ERHIAttachmentStoreOp StencilStoreOp = ERHIAttachmentStoreOp::Discard;
    float ClearDepth = 1.0f;
    uint8_t ClearStencil = 0;
};

struct FRHIRenderPassDesc
{
    IRHIFramebuffer* Framebuffer = nullptr;
    FRHIRect RenderArea;
    TArray<FRHIColorAttachmentOps> ColorAttachments;
    FRHIDepthStencilAttachmentOps DepthStencil;
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return Framebuffer != nullptr && !RenderArea.IsEmpty();
    }
};

struct FRHIResourceBarrierDesc
{
    IRHIResource* Resource = nullptr;
    ERHIResourceState Before = ERHIResourceState::Undefined;
    ERHIResourceState After = ERHIResourceState::Common;
    // For textures, a flattened index (layer * NumMips + mip); all subresources
    // are transitioned when this is 0xFFFFFFFF. Buffers ignore this field.
    uint32_t Subresource = 0xFFFFFFFFu;
};

struct FRHIViewport
{
    float X = 0.0f;
    float Y = 0.0f;
    float Width = 0.0f;
    float Height = 0.0f;
    float MinDepth = 0.0f;
    float MaxDepth = 1.0f;
};

struct FRHIQueueFencePoint
{
    IRHIFence* Fence = nullptr;
    uint64_t Value = 0;
};

struct FRHIQueueSubmitDesc
{
    TArray<IRHICommandList*> CommandLists;
    TArray<FRHIQueueFencePoint> Waits;
    TArray<FRHIQueueFencePoint> Signals;
};

class RHI_API IRHIResource
{
public:
    virtual ~IRHIResource() = default;
    virtual bool IsValid() const = 0;
    virtual const char* GetDebugName() const { return nullptr; }

protected:
    IRHIResource() = default;
    IRHIResource(const IRHIResource&) = delete;
    IRHIResource& operator=(const IRHIResource&) = delete;
};

class RHI_API IRHIBuffer : public IRHIResource
{
public:
    virtual const FRHIBufferCreateDesc& GetDesc() const = 0;
    virtual bool Update(uint64_t Offset, const void* Data, uint64_t Size) = 0;
    // Optional write batching. Backends that do not support a shared mapping
    // retain their existing Update behavior through these default no-op hooks.
    virtual bool BeginUpdateBatch() { return true; }
    virtual bool EndUpdateBatch() { return true; }
    virtual bool Readback(uint64_t Offset, void* Data, uint64_t Size) = 0;
};

class RHI_API IRHITexture : public IRHIResource
{
public:
    virtual const FRHITextureDesc& GetDesc() const = 0;
    virtual bool Update(const FRHITextureRegion& Region, const void* Data, uint64_t DataSize) = 0;
};

class RHI_API IRHITextureView : public IRHIResource
{
public:
    virtual const FRHITextureViewDesc& GetDesc() const = 0;
};

class RHI_API IRHISampler : public IRHIResource
{
public:
    virtual const FRHISamplerDesc& GetDesc() const = 0;
};

class RHI_API IRHIShaderModule : public IRHIResource
{
public:
    virtual const FRHIShaderModuleDesc& GetDesc() const = 0;
};

class RHI_API IRHIResourceLayout : public IRHIResource
{
public:
    virtual const FRHIResourceLayoutDesc& GetDesc() const = 0;
};

class RHI_API IRHIBindingSet : public IRHIResource
{
public:
    virtual const FRHIBindingSetDesc& GetDesc() const = 0;
};

class RHI_API IRHIGraphicsPipeline : public IRHIResource
{
public:
    virtual const FRHIGraphicsPipelineDesc& GetDesc() const = 0;
};

class RHI_API IRHIComputePipeline : public IRHIResource
{
public:
    virtual const FRHIComputePipelineDesc& GetDesc() const = 0;
};

class RHI_API IRHIFramebuffer : public IRHIResource
{
public:
    virtual const FRHIFramebufferDesc& GetDesc() const = 0;
};

class RHI_API IRHISurface : public IRHIResource
{
public:
    virtual const FRHISurfaceDesc& GetDesc() const = 0;
};

// Acquired image views are borrowed from the swap chain and remain valid only
// until the image is presented and reacquired, or the swap chain is resized/destroyed.
class RHI_API IRHISwapChain : public IRHIResource
{
public:
    virtual const FRHISwapChainDesc& GetDesc() const = 0;
    virtual bool IsPresentable() const = 0;
    virtual ERHIResult Resize(uint32_t Width, uint32_t Height) = 0;
    virtual ERHIResult AcquireNextImage(
        IRHITextureView*& OutImage,
        IRHIFence*& OutAcquireFence,
        uint64_t TimeoutNanoseconds) = 0;
    virtual ERHIResult Present(
        const FRHIQueueFencePoint* Waits = nullptr, uint32_t WaitCount = 0) = 0;
    virtual uint32_t GetCurrentImageIndex() const = 0;
};

// Reset an allocator only after every command list recorded from it has finished
// execution on the GPU.
class RHI_API IRHICommandAllocator
{
public:
    virtual ~IRHICommandAllocator() = default;
    virtual bool Reset() = 0;
};

// Command lists are recorded between Begin/End and submitted through a queue.
// The command list, its allocator, and all referenced resources must remain alive
// until the last submission that uses them has completed. Owners synchronize through
// fence points; backend destructors do not implicitly wait for queue/device idle.
class RHI_API IRHICommandList
{
public:
    virtual ~IRHICommandList() = default;

    virtual bool Begin() = 0;
    virtual bool End() = 0;
    virtual bool BeginRenderPass(const FRHIRenderPassDesc& Desc) = 0;
    virtual bool EndRenderPass() = 0;
    virtual bool SetGraphicsPipeline(IRHIGraphicsPipeline& Pipeline) = 0;
    virtual bool SetComputePipeline(IRHIComputePipeline& Pipeline) = 0;
    // Bind a descriptor set by its RHI register space (descriptor set identity),
    // not by an array position in a pipeline's layout list.
    virtual bool SetBindingSet(
        uint32_t RegisterSpace,
        IRHIBindingSet& BindingSet,
        const FRHIBindingOffset* DynamicOffsets = nullptr,
        uint32_t DynamicOffsetCount = 0) = 0;
    virtual bool SetVertexBuffers(uint32_t FirstSlot, const FRHIBufferView* Buffers, uint32_t BufferCount) = 0;
    virtual bool SetIndexBuffer(const FRHIBufferView& Buffer, ERHIIndexFormat Format) = 0;
    virtual bool SetViewport(const FRHIViewport& Viewport) = 0;
    virtual bool SetScissor(const FRHIRect& Scissor) = 0;
    virtual bool Draw(uint32_t VertexCount, uint32_t InstanceCount = 1,
        uint32_t FirstVertex = 0, uint32_t FirstInstance = 0) = 0;
    virtual bool DrawIndexed(uint32_t IndexCount, uint32_t InstanceCount = 1,
        uint32_t FirstIndex = 0, int32_t VertexOffset = 0, uint32_t FirstInstance = 0) = 0;
    virtual bool Dispatch(uint32_t GroupCountX, uint32_t GroupCountY = 1,
        uint32_t GroupCountZ = 1) = 0;
    virtual bool ResourceBarrier(const FRHIResourceBarrierDesc* Barriers, uint32_t BarrierCount) = 0;
    virtual bool DrawIndirect(IRHIBuffer& Arguments, uint64_t Offset,
        uint32_t DrawCount, uint32_t Stride) = 0;
    virtual bool DrawIndexedIndirect(IRHIBuffer& Arguments, uint64_t Offset,
        uint32_t DrawCount, uint32_t Stride) = 0;
    virtual bool DispatchIndirect(IRHIBuffer& Arguments, uint64_t Offset) = 0;
    virtual bool CopyBuffer(IRHIBuffer& Destination, uint64_t DestinationOffset,
        IRHIBuffer& Source, uint64_t SourceOffset, uint64_t Size) = 0;
    virtual bool CopyTexture(IRHITextureView& Destination, const FRHITextureRegion& DestinationRegion,
        IRHITextureView& Source, const FRHITextureRegion& SourceRegion) = 0;
    virtual bool CopyBufferToTexture(IRHITexture& Destination, const FRHITextureRegion& DestinationRegion,
        IRHIBuffer& Source, const FRHITextureDataLayout& SourceLayout) = 0;
    virtual bool CopyTextureToBuffer(IRHIBuffer& Destination, const FRHITextureDataLayout& DestinationLayout,
        IRHITexture& Source, const FRHITextureRegion& SourceRegion) = 0;
    virtual bool ResolveTexture(IRHITexture& Destination, const FRHITextureRegion& DestinationRegion,
        IRHITexture& Source, const FRHITextureRegion& SourceRegion,
        ERHIResolveMode Mode = ERHIResolveMode::Average) = 0;
    virtual void SetBlendConstants(const FRHIColor& Constants) = 0;
    virtual void SetStencilReference(uint8_t FrontReference, uint8_t BackReference) = 0;
    virtual void PushDebugGroup(const char* Name) = 0;
    virtual void PopDebugGroup() = 0;
};

// Submit preserves the order of command lists within one submission. Cross-queue
// dependencies are expressed through Waits and Signals fence points.
class RHI_API IRHICommandQueue
{
public:
    virtual ~IRHICommandQueue() = default;
    virtual ERHICommandQueueType GetType() const = 0;
    virtual ERHIResult Submit(const FRHIQueueSubmitDesc& Desc) = 0;
    virtual ERHIResult WaitIdle() = 0;
};

class RHI_API IRHIFence
{
public:
    virtual ~IRHIFence() = default;
    virtual ERHIFenceType GetType() const = 0;
    virtual ERHIResult Wait(uint64_t Value, uint64_t TimeoutNanoseconds) = 0;
    virtual uint64_t GetCompletedValue() const = 0;
};

inline bool FRHIBufferView::IsValid() const
{
    if (!Buffer || !Buffer->IsValid() || Size == 0)
        return false;
    const uint64_t BufferSize = Buffer->GetDesc().Size;
    return Offset <= BufferSize && Size <= BufferSize - Offset;
}

inline bool FRHITextureViewDesc::IsValid() const
{
    if (!Texture || !Texture->IsValid() || MipLevelCount == 0 || ArrayLayerCount == 0)
        return false;
    const FRHITextureDesc& TextureDesc = Texture->GetDesc();
    return BaseMipLevel < TextureDesc.NumMips
        && MipLevelCount <= TextureDesc.NumMips - BaseMipLevel
        && BaseArrayLayer < TextureDesc.ArrayLayers
        && ArrayLayerCount <= TextureDesc.ArrayLayers - BaseArrayLayer;
}
