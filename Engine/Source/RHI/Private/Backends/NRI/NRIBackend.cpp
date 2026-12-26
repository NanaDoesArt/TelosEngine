#include "NRIBackend.h"

#include "Core.h"
#include "HAL/PlatformTime.h"
#include "Logging/ConsoleDashboard.h"
#include "HAL/NativeWindowHandle.h"
#include "Containers/Map.h"

#include <NRI.h>
#include <NRIDescs.h>
#include <Extensions/NRIDeviceCreation.h>
#include <Extensions/NRISwapChain.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>


namespace
{
    // NRI's default AbortExecution callback calls DebugBreak/SIGTRAP for any
    // positive result, including recoverable resource/pipeline creation
    // failures. Let the RHI propagate those results so callers can report and
    // handle them instead of terminating the process inside NRI.
    void NRI_CALL IgnoreNRIAbortExecution(void*)
    {
    }

    std::atomic<uint64_t> GNRIRequestWaitDiagnosticCounter{0};

    constexpr uint32_t RHI_STAGE_VERTEX = 1u << 0;
    constexpr uint32_t RHI_STAGE_FRAGMENT = 1u << 1;
    constexpr uint32_t RHI_STAGE_COMPUTE = 1u << 2;

    ERHIResult ToRHIResult(nri::Result Result)
    {
        switch (Result)
        {
        case nri::Result::SUCCESS: return ERHIResult::Success;
        case nri::Result::OUT_OF_DATE: return ERHIResult::OutOfDate;
        case nri::Result::DEVICE_LOST: return ERHIResult::DeviceLost;
        case nri::Result::NOT_READY: return ERHIResult::Timeout;
        case nri::Result::UNSUPPORTED: return ERHIResult::Unsupported;
        default: return ERHIResult::Failure;
        }
    }

    nri::GraphicsAPI ToNriGraphicsAPI(ERHIGraphicsAPI API)
    {
        switch (API)
        {
        case ERHIGraphicsAPI::Vulkan: return nri::GraphicsAPI::VK;
        case ERHIGraphicsAPI::Direct3D11: return nri::GraphicsAPI::D3D11;
        case ERHIGraphicsAPI::Direct3D12: return nri::GraphicsAPI::D3D12;
        default: return nri::GraphicsAPI::NONE;
        }
    }

    ERHIGraphicsAPI FromNriGraphicsAPI(nri::GraphicsAPI API)
    {
        if (API == nri::GraphicsAPI::VK) return ERHIGraphicsAPI::Vulkan;
        if (API == nri::GraphicsAPI::D3D11) return ERHIGraphicsAPI::Direct3D11;
        if (API == nri::GraphicsAPI::D3D12) return ERHIGraphicsAPI::Direct3D12;
        return ERHIGraphicsAPI::Default;
    }

    ERHIFormat FromNriFormat(nri::Format Format)
    {
        switch (Format)
        {
        case nri::Format::BGRA8_UNORM: return ERHIFormat::BGRA8Unorm;
        case nri::Format::RGBA8_UNORM: return ERHIFormat::RGBA8Unorm;
        case nri::Format::RGBA8_SRGB: return ERHIFormat::RGBA8Srgb;
        case nri::Format::RGBA16_SFLOAT: return ERHIFormat::RGBA16Float;
        case nri::Format::RGBA32_SFLOAT: return ERHIFormat::RGBA32Float;
        case nri::Format::D24_UNORM_S8_UINT: return ERHIFormat::D24S8;
        case nri::Format::D32_SFLOAT: return ERHIFormat::D32Float;
        default: return ERHIFormat::Unknown;
        }
    }

    nri::Format ToNriFormat(ERHIFormat Format)
    {
        switch (Format)
        {
        case ERHIFormat::BGRA8Unorm: return nri::Format::BGRA8_UNORM;
        case ERHIFormat::RGBA8Unorm: return nri::Format::RGBA8_UNORM;
        case ERHIFormat::RGBA8Srgb: return nri::Format::RGBA8_SRGB;
        case ERHIFormat::RGBA16Float: return nri::Format::RGBA16_SFLOAT;
        case ERHIFormat::RGBA32Float: return nri::Format::RGBA32_SFLOAT;
        case ERHIFormat::D24S8: return nri::Format::D24_UNORM_S8_UINT;
        case ERHIFormat::D32Float: return nri::Format::D32_SFLOAT;
        default: return nri::Format::UNKNOWN;
        }
    }

    nri::Format ToNriVertexFormat(ERHIVertexFormat Format)
    {
        switch (Format)
        {
        case ERHIVertexFormat::Float1: return nri::Format::R32_SFLOAT;
        case ERHIVertexFormat::Float2: return nri::Format::RG32_SFLOAT;
        case ERHIVertexFormat::Float3: return nri::Format::RGB32_SFLOAT;
        case ERHIVertexFormat::Float4: return nri::Format::RGBA32_SFLOAT;
        case ERHIVertexFormat::UInt8x4: return nri::Format::RGBA8_UINT;
        case ERHIVertexFormat::UNorm8x4: return nri::Format::RGBA8_UNORM;
        case ERHIVertexFormat::Int16x2: return nri::Format::RG16_SINT;
        case ERHIVertexFormat::Int16x4: return nri::Format::RGBA16_SINT;
        case ERHIVertexFormat::SNorm16x2: return nri::Format::RG16_SNORM;
        case ERHIVertexFormat::SNorm16x4: return nri::Format::RGBA16_SNORM;
        case ERHIVertexFormat::Float16x2: return nri::Format::RG16_SFLOAT;
        case ERHIVertexFormat::Float16x3: return nri::Format::RGBA16_SFLOAT;
        case ERHIVertexFormat::Float16x4: return nri::Format::RGBA16_SFLOAT;
        case ERHIVertexFormat::UNorm16x2: return nri::Format::RG16_UNORM;
        case ERHIVertexFormat::UNorm16x4: return nri::Format::RGBA16_UNORM;
        case ERHIVertexFormat::SNorm8x4: return nri::Format::RGBA8_SNORM;
        default: return nri::Format::UNKNOWN;
        }
    }

    nri::CompareOp ToNriCompare(ERHIDepthCompare Compare)
    {
        switch (Compare)
        {
        case ERHIDepthCompare::Always: return nri::CompareOp::ALWAYS;
        case ERHIDepthCompare::Less: return nri::CompareOp::LESS;
        case ERHIDepthCompare::LessEqual: return nri::CompareOp::LESS_EQUAL;
        case ERHIDepthCompare::Equal: return nri::CompareOp::EQUAL;
        case ERHIDepthCompare::GreaterEqual: return nri::CompareOp::GREATER_EQUAL;
        case ERHIDepthCompare::Greater: return nri::CompareOp::GREATER;
        case ERHIDepthCompare::NotEqual: return nri::CompareOp::NOT_EQUAL;
        case ERHIDepthCompare::Never: return nri::CompareOp::NEVER;
        default: return nri::CompareOp::NONE;
        }
    }

    nri::BlendFactor ToNriBlendFactor(ERHIBlendFactor Factor)
    {
        switch (Factor)
        {
        case ERHIBlendFactor::Zero: return nri::BlendFactor::ZERO;
        case ERHIBlendFactor::One: return nri::BlendFactor::ONE;
        case ERHIBlendFactor::SourceColor: return nri::BlendFactor::SRC_COLOR;
        case ERHIBlendFactor::OneMinusSourceColor: return nri::BlendFactor::ONE_MINUS_SRC_COLOR;
        case ERHIBlendFactor::DestinationColor: return nri::BlendFactor::DST_COLOR;
        case ERHIBlendFactor::OneMinusDestinationColor: return nri::BlendFactor::ONE_MINUS_DST_COLOR;
        case ERHIBlendFactor::SourceAlpha: return nri::BlendFactor::SRC_ALPHA;
        case ERHIBlendFactor::OneMinusSourceAlpha: return nri::BlendFactor::ONE_MINUS_SRC_ALPHA;
        case ERHIBlendFactor::DestinationAlpha: return nri::BlendFactor::DST_ALPHA;
        case ERHIBlendFactor::OneMinusDestinationAlpha: return nri::BlendFactor::ONE_MINUS_DST_ALPHA;
        case ERHIBlendFactor::ConstantColor: return nri::BlendFactor::CONSTANT_COLOR;
        case ERHIBlendFactor::OneMinusConstantColor: return nri::BlendFactor::ONE_MINUS_CONSTANT_COLOR;
        case ERHIBlendFactor::ConstantAlpha: return nri::BlendFactor::CONSTANT_ALPHA;
        case ERHIBlendFactor::OneMinusConstantAlpha: return nri::BlendFactor::ONE_MINUS_CONSTANT_ALPHA;
        default: return nri::BlendFactor::ONE;
        }
    }

    nri::BlendOp ToNriBlendOperation(ERHIBlendOperation Operation)
    {
        switch (Operation)
        {
        case ERHIBlendOperation::Add: return nri::BlendOp::ADD;
        case ERHIBlendOperation::Subtract: return nri::BlendOp::SUBTRACT;
        case ERHIBlendOperation::ReverseSubtract: return nri::BlendOp::REVERSE_SUBTRACT;
        case ERHIBlendOperation::Minimum: return nri::BlendOp::MIN;
        case ERHIBlendOperation::Maximum: return nri::BlendOp::MAX;
        default: return nri::BlendOp::ADD;
        }
    }

    nri::StencilOp ToNriStencilOperation(ERHIStencilOperation Operation)
    {
        switch (Operation)
        {
        case ERHIStencilOperation::Keep: return nri::StencilOp::KEEP;
        case ERHIStencilOperation::Zero: return nri::StencilOp::ZERO;
        case ERHIStencilOperation::Replace: return nri::StencilOp::REPLACE;
        case ERHIStencilOperation::IncrementClamp: return nri::StencilOp::INCREMENT_AND_CLAMP;
        case ERHIStencilOperation::DecrementClamp: return nri::StencilOp::DECREMENT_AND_CLAMP;
        case ERHIStencilOperation::Invert: return nri::StencilOp::INVERT;
        case ERHIStencilOperation::IncrementWrap: return nri::StencilOp::INCREMENT_AND_WRAP;
        case ERHIStencilOperation::DecrementWrap: return nri::StencilOp::DECREMENT_AND_WRAP;
        default: return nri::StencilOp::KEEP;
        }
    }

    nri::StageBits ToNriStageMask(uint32_t Mask)
    {
        nri::StageBits Result = nri::StageBits::NONE;
        if (Mask & RHI_STAGE_VERTEX) Result = Result | nri::StageBits::VERTEX_SHADER;
        if (Mask & RHI_STAGE_FRAGMENT) Result = Result | nri::StageBits::FRAGMENT_SHADER;
        if (Mask & RHI_STAGE_COMPUTE) Result = Result | nri::StageBits::COMPUTE_SHADER;
        return Result == nri::StageBits::NONE ? nri::StageBits::ALL : Result;
    }

    nri::DescriptorType ToNriDescriptorType(ERHIResourceBindingType Type)
    {
        switch (Type)
        {
        case ERHIResourceBindingType::ConstantBuffer: return nri::DescriptorType::CONSTANT_BUFFER;
        case ERHIResourceBindingType::SampledTexture: return nri::DescriptorType::TEXTURE;
        case ERHIResourceBindingType::Sampler: return nri::DescriptorType::SAMPLER;
        case ERHIResourceBindingType::StorageBuffer: return nri::DescriptorType::STORAGE_BUFFER;
        case ERHIResourceBindingType::StorageTexture: return nri::DescriptorType::STORAGE_TEXTURE;
        default: return nri::DescriptorType::MUTABLE;
        }
    }

    nri::Format ToNriBufferFormat(ERHIBufferFormat Format)
    {
        switch (Format)
        {
        case ERHIBufferFormat::R32Float: return nri::Format::R32_SFLOAT;
        case ERHIBufferFormat::RG32Float: return nri::Format::RG32_SFLOAT;
        case ERHIBufferFormat::RGB32Float: return nri::Format::RGB32_SFLOAT;
        case ERHIBufferFormat::RGBA32Float: return nri::Format::RGBA32_SFLOAT;
        case ERHIBufferFormat::R32SInt: return nri::Format::R32_SINT;
        case ERHIBufferFormat::RG32SInt: return nri::Format::RG32_SINT;
        case ERHIBufferFormat::RGB32SInt: return nri::Format::RGB32_SINT;
        case ERHIBufferFormat::RGBA32SInt: return nri::Format::RGBA32_SINT;
        case ERHIBufferFormat::R32UInt: return nri::Format::R32_UINT;
        case ERHIBufferFormat::RG32UInt: return nri::Format::RG32_UINT;
        case ERHIBufferFormat::RGB32UInt: return nri::Format::RGB32_UINT;
        case ERHIBufferFormat::RGBA32UInt: return nri::Format::RGBA32_UINT;
        default: return nri::Format::UNKNOWN;
        }
    }

    nri::DescriptorType ToNriDescriptorType(const FRHIResourceBindingDesc& Binding)
    {
        if (Binding.Type != ERHIResourceBindingType::StorageBuffer)
            return ToNriDescriptorType(Binding.Type);

        const bool bWritable = Binding.Access != ERHIAccess::Read;
        switch (Binding.BufferViewType)
        {
        case ERHIBufferViewType::Typed:
            return bWritable
                ? nri::DescriptorType::STORAGE_BUFFER
                : nri::DescriptorType::BUFFER;
        case ERHIBufferViewType::Structured:
        case ERHIBufferViewType::ByteAddress:
            return bWritable
                ? nri::DescriptorType::STORAGE_STRUCTURED_BUFFER
                : nri::DescriptorType::STRUCTURED_BUFFER;
        default:
            return nri::DescriptorType::MUTABLE;
        }
    }

    nri::BufferView ToNriBufferView(const FRHIResourceBindingDesc& Binding)
    {
        const bool bWritable = Binding.Access != ERHIAccess::Read;
        switch (Binding.BufferViewType)
        {
        case ERHIBufferViewType::Typed:
            return bWritable ? nri::BufferView::STORAGE_BUFFER : nri::BufferView::BUFFER;
        case ERHIBufferViewType::Structured:
            return bWritable
                ? nri::BufferView::STORAGE_STRUCTURED_BUFFER
                : nri::BufferView::STRUCTURED_BUFFER;
        case ERHIBufferViewType::ByteAddress:
            return bWritable
                ? nri::BufferView::STORAGE_BYTE_ADDRESS_BUFFER
                : nri::BufferView::BYTE_ADDRESS_BUFFER;
        default:
            return nri::BufferView::CONSTANT_BUFFER;
        }
    }

    nri::Topology ToNriTopology(ERHIPrimitiveTopology Topology)
    {
        switch (Topology)
        {
        case ERHIPrimitiveTopology::PointList: return nri::Topology::POINT_LIST;
        case ERHIPrimitiveTopology::LineList: return nri::Topology::LINE_LIST;
        case ERHIPrimitiveTopology::LineStrip: return nri::Topology::LINE_STRIP;
        case ERHIPrimitiveTopology::TriangleStrip: return nri::Topology::TRIANGLE_STRIP;
        case ERHIPrimitiveTopology::TriangleList:
        default: return nri::Topology::TRIANGLE_LIST;
        }
    }

    const char* SemanticForLocation(uint32_t Location, uint32_t& OutIndex)
    {
        OutIndex = 0;
        switch (Location)
        {
        case 0: return "POSITION";
        case 1: return "NORMAL";
        case 2: return "TANGENT";
        case 3: return "BINORMAL";
        case 4: return "TEXCOORD";
        case 5: OutIndex = 1; return "TEXCOORD";
        case 6: return "COLOR";
        case 7: return "BLENDINDICES";
        case 8: return "BLENDWEIGHT";
        default: OutIndex = Location; return "TEXCOORD";
        }
    }

    uint32_t SemanticSlotForElement(ERHIVertexElement Element)
    {
        switch (Element)
        {
        case ERHIVertexElement::Position: return 0;
        case ERHIVertexElement::Normal: return 1;
        case ERHIVertexElement::Tangent: return 2;
        case ERHIVertexElement::Bitangent: return 3;
        case ERHIVertexElement::TexCoord0: return 4;
        case ERHIVertexElement::TexCoord1: return 5;
        case ERHIVertexElement::Color0: return 6;
        case ERHIVertexElement::BlendIndices: return 7;
        case ERHIVertexElement::BlendWeights: return 8;
        default: return 0;
        }
    }

    nri::AccessStage ToNriAccessStage(ERHIResourceState State);
    nri::Layout ToNriLayout(ERHIResourceState State);

    // Direct3D 12 copy command lists only accept COPY/NONE barrier sync and access
    // flags, so non-copy states must be neutralized there (e.g. Common -> CopySource).
    nri::AccessStage ToNriAccessStage(ERHIResourceState State, ERHICommandQueueType QueueType)
    {
        if (QueueType == ERHICommandQueueType::Copy
            && State != ERHIResourceState::CopySource
            && State != ERHIResourceState::CopyDestination)
        {
            return {};
        }
        return ToNriAccessStage(State);
    }

    nri::Layout ToNriLayout(ERHIResourceState State, ERHICommandQueueType QueueType)
    {
        if (QueueType == ERHICommandQueueType::Copy
            && State != ERHIResourceState::Undefined
            && State != ERHIResourceState::CopySource
            && State != ERHIResourceState::CopyDestination)
        {
            // NRI maps Layout::GENERAL to D3D12_BARRIER_LAYOUT_COMMON, the only
            // non-discard layout accepted by copy command lists.
            return nri::Layout::GENERAL;
        }
        return ToNriLayout(State);
    }

    nri::AccessStage ToNriAccessStage(ERHIResourceState State)
    {
        nri::AccessStage Result{};
        switch (State)
        {
        case ERHIResourceState::HostWrite:
            Result.access = nri::AccessBits::HOST_WRITE;
            Result.stages = nri::StageBits::HOST;
            break;
        case ERHIResourceState::VertexBuffer:
            Result.access = nri::AccessBits::VERTEX_BUFFER;
            Result.stages = nri::StageBits::VERTEX_SHADER;
            break;
        case ERHIResourceState::IndexBuffer:
            Result.access = nri::AccessBits::INDEX_BUFFER;
            Result.stages = nri::StageBits::INDEX_INPUT;
            break;
        case ERHIResourceState::ConstantBuffer:
            Result.access = nri::AccessBits::CONSTANT_BUFFER;
            Result.stages = nri::StageBits::ALL_SHADERS;
            break;
        case ERHIResourceState::ShaderResource:
            Result.access = nri::AccessBits::SHADER_RESOURCE;
            Result.stages = nri::StageBits::ALL_SHADERS;
            break;
        case ERHIResourceState::UnorderedAccess:
            Result.access = nri::AccessBits::SHADER_RESOURCE_STORAGE;
            Result.stages = nri::StageBits::ALL_SHADERS;
            break;
        case ERHIResourceState::RenderTarget:
            Result.access = nri::AccessBits::COLOR_ATTACHMENT;
            Result.stages = nri::StageBits::COLOR_ATTACHMENT;
            break;
        case ERHIResourceState::DepthWrite:
            Result.access = nri::AccessBits::DEPTH_STENCIL_ATTACHMENT;
            Result.stages = nri::StageBits::DEPTH_STENCIL_ATTACHMENT;
            break;
        case ERHIResourceState::DepthRead:
            // DepthRead is the read-only depth-attachment state. Sampling a
            // depth texture is expressed separately as ShaderResource; adding
            // SHADER_RESOURCE here would require every depth attachment to be
            // created with sampled-texture usage, even when it is not sampleable.
            Result.access = nri::AccessBits::DEPTH_STENCIL_ATTACHMENT_READ;
            Result.stages = nri::StageBits::DEPTH_STENCIL_ATTACHMENT;
            break;
        case ERHIResourceState::CopySource:
            Result.access = nri::AccessBits::COPY_SOURCE;
            Result.stages = nri::StageBits::COPY;
            break;
        case ERHIResourceState::CopyDestination:
            Result.access = nri::AccessBits::COPY_DESTINATION;
            Result.stages = nri::StageBits::COPY;
            break;
        case ERHIResourceState::IndirectArgument:
            Result.access = nri::AccessBits::ARGUMENT_BUFFER;
            Result.stages = nri::StageBits::INDIRECT;
            break;
        case ERHIResourceState::Present:
            Result.access = nri::AccessBits::NONE;
            Result.stages = nri::StageBits::NONE;
            break;
        default:
            Result.access = nri::AccessBits::NONE;
            Result.stages = nri::StageBits::ALL;
            break;
        }
        return Result;
    }

    nri::Layout ToNriLayout(ERHIResourceState State)
    {
        switch (State)
        {
        case ERHIResourceState::Present: return nri::Layout::PRESENT;
        case ERHIResourceState::HostWrite: return nri::Layout::GENERAL;
        case ERHIResourceState::RenderTarget: return nri::Layout::COLOR_ATTACHMENT;
        case ERHIResourceState::DepthWrite: return nri::Layout::DEPTH_STENCIL_ATTACHMENT;
        case ERHIResourceState::DepthRead: return nri::Layout::DEPTH_STENCIL_READONLY;
        case ERHIResourceState::ShaderResource: return nri::Layout::SHADER_RESOURCE;
        case ERHIResourceState::UnorderedAccess: return nri::Layout::SHADER_RESOURCE_STORAGE;
        case ERHIResourceState::CopySource: return nri::Layout::COPY_SOURCE;
        case ERHIResourceState::CopyDestination: return nri::Layout::COPY_DESTINATION;
        case ERHIResourceState::Undefined: return nri::Layout::UNDEFINED;
        default: return nri::Layout::GENERAL;
        }
    }

    uint32_t ToSampleCountMask(uint32_t NativeSupport)
    {
        uint32_t Result = NativeSupport != 0 ? (1u << 1) : 0;
        if (NativeSupport & static_cast<uint32_t>(nri::FormatSupportBits::MULTISAMPLE_2X)) Result |= 1u << 2;
        if (NativeSupport & static_cast<uint32_t>(nri::FormatSupportBits::MULTISAMPLE_4X)) Result |= 1u << 4;
        if (NativeSupport & static_cast<uint32_t>(nri::FormatSupportBits::MULTISAMPLE_8X)) Result |= 1u << 8;
        return Result;
    }

    uint32_t GetFormatBytesPerPixel(ERHIFormat Format)
    {
        switch (Format)
        {
        case ERHIFormat::BGRA8Unorm:
        case ERHIFormat::RGBA8Unorm:
        case ERHIFormat::RGBA8Srgb:
        case ERHIFormat::D24S8:
        case ERHIFormat::D32Float: return 4;
        case ERHIFormat::RGBA16Float: return 8;
        case ERHIFormat::RGBA32Float: return 16;
        default: return 0;
        }
    }

    bool ComputeTextureBufferRangeEnd(const FRHITextureDataLayout& Layout,
        uint32_t Height, uint32_t Depth, uint64_t MinRowBytes, uint64_t& OutEnd)
    {
        if (Height == 0 || Depth == 0 || Layout.RowPitch < MinRowBytes
            || Layout.SlicePitch < static_cast<uint64_t>(Layout.RowPitch) * Height)
            return false;
        const uint64_t SliceIndex = Depth - 1;
        const uint64_t RowIndex = Height - 1;
        if (SliceIndex != 0 && Layout.SlicePitch > (UINT64_MAX - Layout.BufferOffset) / SliceIndex)
            return false;
        const uint64_t AfterSlices = Layout.BufferOffset + Layout.SlicePitch * SliceIndex;
        if (RowIndex != 0 && Layout.RowPitch > (UINT64_MAX - AfterSlices) / RowIndex)
            return false;
        const uint64_t AfterRows = AfterSlices + static_cast<uint64_t>(Layout.RowPitch) * RowIndex;
        if (MinRowBytes > UINT64_MAX - AfterRows)
            return false;
        OutEnd = AfterRows + MinRowBytes;
        return true;
    }
}

class FNRIDevice;

class FNRIBuffer final : public IRHIBuffer
{
public:
    FNRIBuffer(FNRIDevice& InDevice, nri::Buffer* InNative, const FRHIBufferCreateDesc& InDesc,
        nri::MemoryLocation InLocation);
    ~FNRIBuffer() override;

    bool IsValid() const override { return Device && Native; }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHIBufferCreateDesc& GetDesc() const override { return Desc; }
    bool Update(uint64_t Offset, const void* Data, uint64_t Size) override;
    bool BeginUpdateBatch() override;
    bool EndUpdateBatch() override;
    bool Readback(uint64_t Offset, void* Data, uint64_t Size) override;

    nri::Buffer* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }
    nri::MemoryLocation GetMemoryLocation() const { return MemoryLocation; }

private:
    FNRIDevice* Device = nullptr;
    nri::Buffer* Native = nullptr;
    FRHIBufferCreateDesc Desc;
    nri::MemoryLocation MemoryLocation = nri::MemoryLocation::DEVICE;
    // Non-null only while an explicit update batch owns the buffer mapping.
    void* MappedUpdateData = nullptr;
};

class FNRITexture final : public IRHITexture
{
public:
    FNRITexture(FNRIDevice& InDevice, nri::Texture* InNative, const FRHITextureDesc& InDesc, bool bInOwnsNative);
    ~FNRITexture() override;

    bool IsValid() const override { return Device && Native; }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHITextureDesc& GetDesc() const override { return Desc; }
    bool Update(const FRHITextureRegion& Region, const void* Data, uint64_t DataSize) override;

    nri::Texture* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }
    bool OwnsNative() const { return bOwnsNative; }
    uint32_t GetSubresourceCount() const { return static_cast<uint32_t>(SubresourceStates.size()); }
    ERHIResourceState GetSubresourceState(uint32_t Subresource) const
    {
        return Subresource < SubresourceStates.size()
            ? SubresourceStates[Subresource] : ERHIResourceState::Undefined;
    }
    void SetSubresourceState(uint32_t Subresource, ERHIResourceState State)
    {
        if (Subresource < SubresourceStates.size())
            SubresourceStates[Subresource] = State;
    }

private:
    FNRIDevice* Device = nullptr;
    nri::Texture* Native = nullptr;
    FRHITextureDesc Desc;
    bool bOwnsNative = false;
    std::vector<ERHIResourceState> SubresourceStates;
};

class FNRITextureView final : public IRHITextureView
{
public:
    FNRITextureView(FNRIDevice& InDevice, FNRITexture& InTexture, const FRHITextureViewDesc& InDesc);
    ~FNRITextureView() override;

    bool Initialize();
    bool IsValid() const override;
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHITextureViewDesc& GetDesc() const override { return Desc; }

    nri::Descriptor* GetSampledDescriptor() const { return SampledDescriptor; }
    nri::Descriptor* GetStorageDescriptor() const { return StorageDescriptor; }
    nri::Descriptor* GetColorAttachmentDescriptor() const { return ColorDescriptor; }
    nri::Descriptor* GetDepthStencilAttachmentDescriptor() const { return DepthDescriptor; }
    FNRIDevice* GetDevice() const { return Device; }
    nri::Descriptor* GetAttachmentDescriptor() const
    {
        return DepthDescriptor ? DepthDescriptor : ColorDescriptor;
    }
    FNRITexture& GetTexture() const { return *Texture; }

private:
    FNRIDevice* Device = nullptr;
    FNRITexture* Texture = nullptr;
    FRHITextureViewDesc Desc;
    nri::Descriptor* SampledDescriptor = nullptr;
    nri::Descriptor* StorageDescriptor = nullptr;
    nri::Descriptor* ColorDescriptor = nullptr;
    nri::Descriptor* DepthDescriptor = nullptr;
};

class FNRISampler final : public IRHISampler
{
public:
    FNRISampler(FNRIDevice& InDevice, nri::Descriptor* InNative, const FRHISamplerDesc& InDesc)
        : Device(&InDevice), Native(InNative), Desc(InDesc) {}
    ~FNRISampler() override;

    bool IsValid() const override { return Device && Native; }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHISamplerDesc& GetDesc() const override { return Desc; }
    nri::Descriptor* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }

private:
    FNRIDevice* Device = nullptr;
    nri::Descriptor* Native = nullptr;
    FRHISamplerDesc Desc;
};

class FNRIShaderModule final : public IRHIShaderModule
{
public:
    explicit FNRIShaderModule(const FRHIShaderModuleDesc& InDesc)
        : Desc(InDesc)
    {
        if (InDesc.Code && InDesc.CodeSize > 0 && InDesc.CodeSize <= static_cast<uint64_t>(std::numeric_limits<size_t>::max()))
        {
            const uint8_t* Bytes = static_cast<const uint8_t*>(InDesc.Code);
            Code.assign(Bytes, Bytes + static_cast<size_t>(InDesc.CodeSize));
            Desc.Code = Code.data();
        }

        // Shader modules outlive the compiler's temporary descriptors. Keep
        // entry-point/debug strings alongside the copied bytecode.
        if (InDesc.EntryPoint)
            EntryPointStorage = InDesc.EntryPoint;
        if (InDesc.DebugName)
            DebugNameStorage = InDesc.DebugName;
        Desc.EntryPoint = EntryPointStorage.empty() ? "main" : EntryPointStorage.c_str();
        Desc.DebugName = DebugNameStorage.empty() ? nullptr : DebugNameStorage.c_str();
    }

    bool IsValid() const override
    {
        return !Code.empty() && Desc.Code != nullptr
            && Desc.EntryPoint != nullptr && Desc.EntryPoint[0] != '\0';
    }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHIShaderModuleDesc& GetDesc() const override { return Desc; }

private:
    FRHIShaderModuleDesc Desc;
    std::vector<uint8_t> Code;
    std::string EntryPointStorage;
    std::string DebugNameStorage;
};

class FNRIResourceLayout final : public IRHIResourceLayout
{
public:
    explicit FNRIResourceLayout(const FRHIResourceLayoutDesc& InDesc) : Desc(InDesc) {}
    bool IsValid() const override { return true; }
    const char* GetDebugName() const override { return Desc.DebugName.IsEmpty() ? nullptr : Desc.DebugName.CStr(); }
    const FRHIResourceLayoutDesc& GetDesc() const override { return Desc; }
private:
    FRHIResourceLayoutDesc Desc;
};

class FNRIBindingSet final : public IRHIBindingSet
{
public:
    explicit FNRIBindingSet(const FRHIBindingSetDesc& InDesc) : Desc(InDesc) {}
    bool IsValid() const override { return Desc.Layout != nullptr; }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHIBindingSetDesc& GetDesc() const override { return Desc; }
private:
    FRHIBindingSetDesc Desc;
};

class FNRIPipelineLayout
{
public:
    explicit FNRIPipelineLayout(FNRIDevice& InDevice) : Device(&InDevice) {}
    ~FNRIPipelineLayout();

    bool Initialize(const TArray<IRHIResourceLayout*>& Layouts);
    bool IsValid() const { return Device && Native; }
    nri::PipelineLayout* GetNative() const { return Native; }
    uint32_t FindRangeIndex(uint32_t RegisterSpace, uint32_t Binding) const;
    uint32_t FindRootDescriptorIndex(uint32_t RegisterSpace, uint32_t Binding) const;
    bool HasDescriptorRanges(uint32_t RegisterSpace) const;
    FNRIResourceLayout* GetResourceLayout(uint32_t RegisterSpace) const;
    bool GetNativeSetIndex(uint32_t RegisterSpace, uint32_t& OutSetIndex) const;
    uint32_t GetNativeSetCount() const { return NativeSetCount; }

private:
    struct FSpaceLayout
    {
        uint32_t RegisterSpace = 0;
        FNRIResourceLayout* Layout = nullptr;
        // Index into PipelineLayoutDesc::descriptorSets (and NRI descriptor-set
        // APIs). This is not the register space; NRI maps the array entry back
        // to its native set via DescriptorSetDesc::registerSpace.
        uint32_t NativeSetIndex = std::numeric_limits<uint32_t>::max();
        std::vector<nri::DescriptorRangeDesc> Ranges;
        std::vector<uint32_t> RangeIndices;
    };
    struct FRootBinding
    {
        uint32_t RegisterSpace = 0;
        uint32_t Binding = 0;
        uint32_t RootDescriptorIndex = 0;
    };

    FNRIDevice* Device = nullptr;
    nri::PipelineLayout* Native = nullptr;
    std::vector<FSpaceLayout> SpaceLayouts;
    std::vector<FRootBinding> RootBindings;
    uint32_t NativeSetCount = 0;
};

class FNRIGraphicsPipeline final : public IRHIGraphicsPipeline
{
public:
    FNRIGraphicsPipeline(FNRIDevice& InDevice, nri::Pipeline* InNative, const FRHIGraphicsPipelineDesc& InDesc,
        TUniquePtr<FNRIPipelineLayout>&& InLayout);
    ~FNRIGraphicsPipeline() override;

    bool IsValid() const override { return Device && Native && Layout.IsValid(); }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHIGraphicsPipelineDesc& GetDesc() const override { return Desc; }
    nri::Pipeline* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }
    FNRIPipelineLayout& GetLayout() const { return *Layout; }

private:
    FNRIDevice* Device = nullptr;
    nri::Pipeline* Native = nullptr;
    FRHIGraphicsPipelineDesc Desc;
    TUniquePtr<FNRIPipelineLayout> Layout;
};

class FNRIComputePipeline final : public IRHIComputePipeline
{
public:
    FNRIComputePipeline(FNRIDevice& InDevice, nri::Pipeline* InNative,
        const FRHIComputePipelineDesc& InDesc, TUniquePtr<FNRIPipelineLayout>&& InLayout);
    ~FNRIComputePipeline() override;

    bool IsValid() const override { return Device && Native && Layout.IsValid(); }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHIComputePipelineDesc& GetDesc() const override { return Desc; }
    nri::Pipeline* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }
    FNRIPipelineLayout& GetLayout() const { return *Layout; }

private:
    FNRIDevice* Device = nullptr;
    nri::Pipeline* Native = nullptr;
    FRHIComputePipelineDesc Desc;
    TUniquePtr<FNRIPipelineLayout> Layout;
};

class FNRIFramebuffer final : public IRHIFramebuffer
{
public:
    FNRIFramebuffer(FNRIDevice& InDevice, const FRHIFramebufferDesc& InDesc) : Device(&InDevice), Desc(InDesc) {}
    bool IsValid() const override;
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHIFramebufferDesc& GetDesc() const override { return Desc; }
    FNRIDevice* GetDevice() const { return Device; }
private:
    FNRIDevice* Device = nullptr;
    FRHIFramebufferDesc Desc;
};

class FNRISurface final : public IRHISurface
{
public:
    FNRISurface(FNRIDevice& InDevice, const FRHISurfaceDesc& InDesc) : Device(&InDevice), Desc(InDesc) {}
    bool IsValid() const override;
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHISurfaceDesc& GetDesc() const override { return Desc; }
    FNRIDevice* GetDevice() const { return Device; }
private:
    FNRIDevice* Device = nullptr;
    FRHISurfaceDesc Desc;
};

struct FDeferredCollectionDiagnostics
{
    double MutexWaitMilliseconds = 0.0;
    double CollectionMilliseconds = 0.0;
    uint64_t ObjectsExamined = 0;
    uint64_t ObjectsDestroyed = 0;
};

class FNRIFence final : public IRHIFence
{
public:
    FNRIFence(FNRIDevice& InDevice, nri::Fence* InNative, bool bInOwnsNative = true,
        ERHIFenceType InType = ERHIFenceType::Timeline, uint64_t InInitialValue = 0)
        : Device(&InDevice), Native(InNative), bOwnsNative(bInOwnsNative), Type(InType),
          LastQueuedSignal(InInitialValue) {}
    ~FNRIFence() override;

    ERHIFenceType GetType() const override { return Type; }
    ERHIResult Wait(uint64_t Value, uint64_t TimeoutNanoseconds) override;
    uint64_t GetCompletedValue() const override;
    nri::Fence* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }
    bool CanQueueSignal(uint64_t Value) const { return Value > LastQueuedSignal; }
    void MarkQueuedSignal(uint64_t Value) { LastQueuedSignal = Value; }

private:
    FNRIDevice* Device = nullptr;
    nri::Fence* Native = nullptr;
    bool bOwnsNative = true;
    ERHIFenceType Type = ERHIFenceType::Timeline;
    uint64_t LastQueuedSignal = 0;
};

class FNRICommandAllocator final : public IRHICommandAllocator
{
public:
    FNRICommandAllocator(FNRIDevice& InDevice, nri::CommandAllocator* InNative,
        nri::Queue* InQueue, ERHICommandQueueType InType)
        : Device(&InDevice), Native(InNative), Queue(InQueue), Type(InType) {}
    ~FNRICommandAllocator() override;

    bool Reset() override;
    nri::CommandAllocator* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }
    nri::Queue* GetQueue() const { return Queue; }
    ERHICommandQueueType GetType() const { return Type; }

private:
    FNRIDevice* Device = nullptr;
    nri::CommandAllocator* Native = nullptr;
    nri::Queue* Queue = nullptr;
    ERHICommandQueueType Type = ERHICommandQueueType::Graphics;
};

class FNRIQueue final : public IRHICommandQueue
{
public:
    FNRIQueue(FNRIDevice& InDevice, nri::Queue* InNative, ERHICommandQueueType InType)
        : Device(&InDevice), Native(InNative), Type(InType) {}
    ERHICommandQueueType GetType() const override { return Type; }
    ERHIResult Submit(const FRHIQueueSubmitDesc& Desc) override;
    ERHIResult WaitIdle() override;
    nri::Queue* GetNative() const { return Native; }
private:
    FNRIDevice* Device = nullptr;
    nri::Queue* Native = nullptr;
    ERHICommandQueueType Type = ERHICommandQueueType::Graphics;
};

class FNRICommandList final : public IRHICommandList
{
public:
    FNRICommandList(FNRIDevice& InDevice, nri::CommandBuffer* InNative,
        FNRICommandAllocator& InAllocator, nri::DescriptorPool* InDescriptorPool);
    ~FNRICommandList() override;

    bool Begin() override;
    bool End() override;
    bool BeginRenderPass(const FRHIRenderPassDesc& Desc) override;
    bool EndRenderPass() override;
    bool SetGraphicsPipeline(IRHIGraphicsPipeline& Pipeline) override;
    bool SetComputePipeline(IRHIComputePipeline& Pipeline) override;
    bool SetBindingSet(uint32_t RegisterSpace, IRHIBindingSet& BindingSet,
        const FRHIBindingOffset* DynamicOffsets, uint32_t DynamicOffsetCount) override;
    bool SetVertexBuffers(uint32_t FirstSlot, const FRHIBufferView* Buffers, uint32_t BufferCount) override;
    bool SetIndexBuffer(const FRHIBufferView& Buffer, ERHIIndexFormat Format) override;
    bool SetViewport(const FRHIViewport& Viewport) override;
    bool SetScissor(const FRHIRect& Scissor) override;
    bool Draw(uint32_t VertexCount, uint32_t InstanceCount, uint32_t FirstVertex, uint32_t FirstInstance) override;
    bool DrawIndexed(uint32_t IndexCount, uint32_t InstanceCount, uint32_t FirstIndex, int32_t VertexOffset, uint32_t FirstInstance) override;
    bool Dispatch(uint32_t GroupCountX, uint32_t GroupCountY, uint32_t GroupCountZ) override;
    bool ResourceBarrier(const FRHIResourceBarrierDesc* Barriers, uint32_t BarrierCount) override;
    bool DrawIndirect(IRHIBuffer& Arguments, uint64_t Offset, uint32_t DrawCount, uint32_t Stride) override;
    bool DrawIndexedIndirect(IRHIBuffer& Arguments, uint64_t Offset, uint32_t DrawCount, uint32_t Stride) override;
    bool DispatchIndirect(IRHIBuffer& Arguments, uint64_t Offset) override;
    bool CopyBuffer(IRHIBuffer& Destination, uint64_t DestinationOffset, IRHIBuffer& Source, uint64_t SourceOffset, uint64_t Size) override;
    bool CopyTexture(IRHITextureView& Destination, const FRHITextureRegion& DestinationRegion,
        IRHITextureView& Source, const FRHITextureRegion& SourceRegion) override;
    bool CopyBufferToTexture(IRHITexture& Destination, const FRHITextureRegion& DestinationRegion,
        IRHIBuffer& Source, const FRHITextureDataLayout& SourceLayout) override;
    bool CopyTextureToBuffer(IRHIBuffer& Destination, const FRHITextureDataLayout& DestinationLayout,
        IRHITexture& Source, const FRHITextureRegion& SourceRegion) override;
    bool ResolveTexture(IRHITexture& Destination, const FRHITextureRegion& DestinationRegion,
        IRHITexture& Source, const FRHITextureRegion& SourceRegion, ERHIResolveMode Mode) override;
    void SetBlendConstants(const FRHIColor& Constants) override;
    void SetStencilReference(uint8_t FrontReference, uint8_t BackReference) override;
    void PushDebugGroup(const char* Name) override;
    void PopDebugGroup() override;

    nri::CommandBuffer* GetNative() const { return Native; }
    FNRIDevice* GetDevice() const { return Device; }
    bool IsExecutable() const { return bExecutable; }
    ERHICommandQueueType GetQueueType() const { return Allocator ? Allocator->GetType() : ERHICommandQueueType::Graphics; }
    void CommitPendingTextureStates();

private:
    FNRIDevice* Device = nullptr;
    nri::CommandBuffer* Native = nullptr;
    FNRICommandAllocator* Allocator = nullptr;
    nri::DescriptorPool* DescriptorPool = nullptr;
    struct FDynamicBindingCache
    {
        uint32_t Binding = 0;
        FNRIBuffer* Buffer = nullptr;
        uint64_t ResourceBufferOffset = 0;
        uint64_t BufferRange = 0;
        uint32_t RootIndex = 0;
        nri::Descriptor* Descriptor = nullptr;
    };
    struct FDynamicBufferViewCache
    {
        FNRIBuffer* Buffer = nullptr;
        uint64_t ResourceBufferOffset = 0;
        uint64_t BufferRange = 0;
        nri::Descriptor* Descriptor = nullptr;
    };
    struct FDynamicRootDescriptorState
    {
        const FNRIPipelineLayout* PipelineLayout = nullptr;
        nri::BindPoint BindPoint = nri::BindPoint::GRAPHICS;
        uint32_t RootIndex = 0;
        nri::Descriptor* Descriptor = nullptr;
        uint32_t Offset = 0;
    };
    struct FNativeBindingSetCache
    {
        const FNRIBindingSet* BindingSet = nullptr;
        const FNRIPipelineLayout* PipelineLayout = nullptr;
        uint32_t RegisterSpace = 0;
        uint32_t NativeSetIndex = 0;
        nri::DescriptorSet* NativeSet = nullptr;
        bool bHasDescriptorRanges = false;
        std::vector<FDynamicBindingCache> DynamicBindings;
    };
    struct FPendingTextureState
    {
        FNRITexture* Texture = nullptr;
        uint32_t Subresource = 0;
        ERHIResourceState State = ERHIResourceState::Undefined;
    };

    std::vector<nri::Descriptor*> OwnedBufferViews;
    // Dynamic CBV views are shared between binding-set variants for the same
    // buffer/range and live until this command list's next fence-safe Begin().
    std::vector<FDynamicBufferViewCache> DynamicBufferViews;
    // Root descriptor state belongs to the command list, not one binding-set
    // variant. This avoids redundant CmdSetRootDescriptor calls when variants switch.
    std::vector<FDynamicRootDescriptorState> RootDescriptorStates;
    std::vector<FNativeBindingSetCache> NativeBindingSets;
    std::vector<FPendingTextureState> PendingTextureStates;
    TMap<uint32_t, const FNRIBindingSet*> BoundDescriptorSets;
    FNRIPipelineLayout* CurrentLayout = nullptr;
    nri::BindPoint CurrentBindPoint = nri::BindPoint::GRAPHICS;
    bool bRecording = false;
    bool bRenderPass = false;
    bool bExecutable = false;
};

class FNRISwapChain final : public IRHISwapChain
{
public:
    FNRISwapChain(FNRIDevice& InDevice, const FRHISwapChainDesc& InDesc, FNRISurface& InSurface);
    ~FNRISwapChain() override;

    bool Initialize();
    bool IsValid() const override { return Device && Native; }
    const char* GetDebugName() const override { return Desc.DebugName; }
    const FRHISwapChainDesc& GetDesc() const override { return Desc; }
    bool IsPresentable() const override { return Native != nullptr && !Images.IsEmpty(); }
    ERHIResult Resize(uint32_t Width, uint32_t Height) override;
    ERHIResult AcquireNextImage(IRHITextureView*& OutImage, IRHIFence*& OutAcquireFence,
        uint64_t TimeoutNanoseconds) override;
    ERHIResult Present(const FRHIQueueFencePoint* Waits, uint32_t WaitCount) override;
    uint32_t GetCurrentImageIndex() const override { return CurrentImageIndex; }

private:
    bool CreateNative();
    void DestroyNative();

    FNRIDevice* Device = nullptr;
    FRHISwapChainDesc Desc;
    FNativeWindowHandle Window;
    nri::SwapChain* Native = nullptr;
    TArray<TUniquePtr<FNRITexture>> Images;
    TArray<TUniquePtr<FNRITextureView>> ImageViews;
    TArray<TUniquePtr<FNRIFence>> AcquireSemaphores;
    TArray<TUniquePtr<FNRIFence>> ReleaseSemaphores;
    // Acquire semaphores are binary; each slot is reusable only after the
    // graphics queue has consumed its previous wait. Track that completion
    // with a timeline fence instead of stalling the entire queue.
    TUniquePtr<IRHIFence> AcquireConsumptionFence;
    TArray<uint64_t> AcquireSemaphoreRetirementValues;
    uint64_t AcquireConsumptionFenceValue = 0;
    uint32_t CurrentAcquireSemaphoreIndex = 0;
    uint32_t CurrentImageIndex = 0;
    uint64_t FrameIndex = 0;
    uint64_t PresentId = 0;
};

class FNRIDevice final : public IRHIDevice
{
public:
    FNRIDevice() = default;
    ~FNRIDevice() override { Shutdown(); }

    bool Initialize(const FRHIDeviceDesc& Desc) override;
    void Shutdown() override;
    bool IsInitialized() const override { return Native != nullptr; }

    const char* GetBackendName() const override { return "NRI"; }
    ERHIGraphicsAPI GetGraphicsAPI() const override;
    FRHIAdapterInfo GetAdapterInfo() const override;
    bool SupportsDedicatedQueueSubmissionThread() const override
    {
        const ERHIGraphicsAPI API = GetGraphicsAPI();
        return API == ERHIGraphicsAPI::Vulkan || API == ERHIGraphicsAPI::Direct3D12;
    }
    FRHIDeviceCapabilities GetCapabilities() const override;
    FRHIFormatCapabilities GetFormatCapabilities(ERHIFormat Format) const override;

    TUniquePtr<IRHIBuffer> CreateBuffer(const FRHIBufferCreateDesc& Desc, const void* InitialData) override;
    TUniquePtr<IRHITexture> CreateTexture(const FRHITextureDesc& Desc) override;
    TUniquePtr<IRHITextureView> CreateTextureView(const FRHITextureViewDesc& Desc) override;
    TUniquePtr<IRHISampler> CreateSampler(const FRHISamplerDesc& Desc) override;
    TUniquePtr<IRHIShaderModule> CreateShaderModule(const FRHIShaderModuleDesc& Desc) override;
    TUniquePtr<IRHIResourceLayout> CreateResourceLayout(const FRHIResourceLayoutDesc& Desc) override;
    TUniquePtr<IRHIBindingSet> CreateBindingSet(const FRHIBindingSetDesc& Desc) override;
    TUniquePtr<IRHIGraphicsPipeline> CreateGraphicsPipeline(const FRHIGraphicsPipelineDesc& Desc) override;
    TUniquePtr<IRHIComputePipeline> CreateComputePipeline(const FRHIComputePipelineDesc& Desc) override;
    TUniquePtr<IRHIFramebuffer> CreateFramebuffer(const FRHIFramebufferDesc& Desc) override;
    TUniquePtr<IRHISurface> CreateSurface(const FRHISurfaceDesc& Desc) override;
    TUniquePtr<IRHISwapChain> CreateSwapChain(const FRHISwapChainDesc& Desc) override;
    TUniquePtr<IRHICommandAllocator> CreateCommandAllocator(ERHICommandQueueType Type) override;
    TUniquePtr<IRHICommandList> CreateCommandList(ERHICommandQueueType Type, IRHICommandAllocator& Allocator) override;
    IRHICommandQueue* GetCommandQueue(ERHICommandQueueType Type) override;
    TUniquePtr<IRHIFence> CreateFence(uint64_t InitialValue = 0) override;
    void WaitIdle() override;

    nri::CoreInterface& GetCore() { return Core; }
    const nri::CoreInterface& GetCore() const { return Core; }
    nri::SwapChainInterface& GetSwapChainInterface() { return SwapChainInterface; }
    nri::Device* GetNative() const { return Native; }
    uint32_t GetConstantBufferOffsetAlignment() const
    {
        return std::max(1u, NativeDesc.memoryAlignment.constantBufferOffset);
    }
    std::mutex& GetApiMutex() { return ApiMutex; }
    nri::DescriptorPool* CreateCommandDescriptorPool();
    void ResetCommandDescriptorPool(nri::DescriptorPool* Pool);
    void DestroyCommandDescriptorPool(nri::DescriptorPool* Pool);
    bool AllocateDescriptorSet(
        nri::DescriptorPool* Pool,
        FNRIPipelineLayout& Layout,
        uint32_t SetIndex,
        nri::DescriptorSet*& OutSet);
    void DeferDescriptorDestroy(nri::Descriptor* Descriptor);
    void DeferBufferDestroy(nri::Buffer* Buffer);
    void DeferTextureDestroy(nri::Texture* Texture);
    void DeferPipelineDestroy(nri::Pipeline* Pipeline);
    void DeferPipelineLayoutDestroy(nri::PipelineLayout* Layout);

private:
    friend class FNRIQueue;
    friend class FNRIFence;
    struct FQueueRetirementPoint
    {
        uint64_t Values[3] = {0, 0, 0};
    };

    template <typename T>
    struct FDeferredNativeObject
    {
        T* Native = nullptr;
        FQueueRetirementPoint RetirementPoint;
    };

    FNRIFence* GetQueueRetirementFence(ERHICommandQueueType Type) const;
    uint64_t GetNextQueueRetirementValue(ERHICommandQueueType Type) const;
    void CommitQueueRetirementValue(ERHICommandQueueType Type, uint64_t Value);
    FQueueRetirementPoint CaptureRetirementPointLocked() const;
    bool IsRetirementPointCompleteLocked(const FQueueRetirementPoint& Point) const;
    void CollectDeferredResourcesLocked();
    FDeferredCollectionDiagnostics CollectDeferredResources(bool bCaptureDiagnostics = false);
    void DestroyDeferredResourcesLocked();

    bool LoadInterfaces();
    bool SelectAdapter(const FRHIDeviceDesc& Desc, nri::GraphicsAPI API, nri::AdapterDesc& OutAdapter);

    nri::Device* Native = nullptr;
    nri::CoreInterface Core{};
    nri::SwapChainInterface SwapChainInterface{};
    nri::DeviceDesc NativeDesc{};
    nri::AdapterDesc SelectedAdapter{};
    std::vector<FDeferredNativeObject<nri::Descriptor>> DeferredDescriptors;
    std::vector<FDeferredNativeObject<nri::Buffer>> DeferredBuffers;
    std::vector<FDeferredNativeObject<nri::Texture>> DeferredTextures;
    std::vector<FDeferredNativeObject<nri::Pipeline>> DeferredPipelines;
    std::vector<FDeferredNativeObject<nri::PipelineLayout>> DeferredPipelineLayouts;
    TUniquePtr<IRHIFence> GraphicsRetirementFence;
    TUniquePtr<IRHIFence> ComputeRetirementFence;
    TUniquePtr<IRHIFence> CopyRetirementFence;
    uint64_t LastGraphicsRetirementValue = 0;
    uint64_t LastComputeRetirementValue = 0;
    uint64_t LastCopyRetirementValue = 0;
    nri::Queue* GraphicsQueue = nullptr;
    nri::Queue* ComputeQueue = nullptr;
    nri::Queue* CopyQueue = nullptr;
    TUniquePtr<FNRIQueue> GraphicsQueueWrapper;
    TUniquePtr<FNRIQueue> ComputeQueueWrapper;
    TUniquePtr<FNRIQueue> CopyQueueWrapper;
    std::mutex ApiMutex;
};

bool FNRISurface::IsValid() const
{
    return Device && Device->IsInitialized() && Desc.IsValid();
}

FNRIBuffer::FNRIBuffer(FNRIDevice& InDevice, nri::Buffer* InNative,
    const FRHIBufferCreateDesc& InDesc, nri::MemoryLocation InLocation)
    : Device(&InDevice), Native(InNative), Desc(InDesc), MemoryLocation(InLocation)
{
}

FNRIBuffer::~FNRIBuffer()
{
    EndUpdateBatch();
    if (Device && Native)
        Device->DeferBufferDestroy(Native);
}

bool FNRIBuffer::BeginUpdateBatch()
{
    if (!IsValid() || MappedUpdateData
        || (MemoryLocation != nri::MemoryLocation::HOST_UPLOAD
            && MemoryLocation != nri::MemoryLocation::DEVICE_UPLOAD))
    {
        return false;
    }

    // D3D11 dynamic upload buffers require the normal per-update mapping path.
    // Vulkan and D3D12 can keep upload memory mapped through command recording.
    if (Device->GetGraphicsAPI() == ERHIGraphicsAPI::Direct3D11)
        return true;

    MappedUpdateData = Device->GetCore().MapBuffer(*Native, 0, Desc.Size);
    return MappedUpdateData != nullptr;
}

bool FNRIBuffer::EndUpdateBatch()
{
    if (!MappedUpdateData)
        return true;
    if (!Device || !Native)
        return false;

    Device->GetCore().UnmapBuffer(*Native);
    MappedUpdateData = nullptr;
    return true;
}

bool FNRIBuffer::Update(uint64_t Offset, const void* Data, uint64_t Size)
{
    if (!IsValid() || !Data || Size == 0 || Offset > Desc.Size || Size > Desc.Size - Offset)
        return false;
    if (MemoryLocation != nri::MemoryLocation::HOST_UPLOAD
        && MemoryLocation != nri::MemoryLocation::DEVICE_UPLOAD)
        return false;

    if (MappedUpdateData)
    {
        std::memcpy(static_cast<uint8_t*>(MappedUpdateData) + static_cast<size_t>(Offset),
            Data, static_cast<size_t>(Size));
        return true;
    }

    void* Mapped = Device->GetCore().MapBuffer(*Native, Offset, Size);
    if (!Mapped)
        return false;
    std::memcpy(Mapped, Data, static_cast<size_t>(Size));
    Device->GetCore().UnmapBuffer(*Native);
    return true;
}

bool FNRIBuffer::Readback(uint64_t Offset, void* Data, uint64_t Size)
{
    if (!IsValid() || !Data || Size == 0 || Offset > Desc.Size || Size > Desc.Size - Offset)
        return false;
    if (MemoryLocation != nri::MemoryLocation::HOST_READBACK)
        return false;

    void* Mapped = Device->GetCore().MapBuffer(*Native, Offset, Size);
    if (!Mapped)
        return false;
    std::memcpy(Data, Mapped, static_cast<size_t>(Size));
    Device->GetCore().UnmapBuffer(*Native);
    return true;
}

FNRITexture::FNRITexture(FNRIDevice& InDevice, nri::Texture* InNative,
    const FRHITextureDesc& InDesc, bool bInOwnsNative)
    : Device(&InDevice), Native(InNative), Desc(InDesc), bOwnsNative(bInOwnsNative),
      SubresourceStates(static_cast<size_t>(InDesc.NumMips) * InDesc.ArrayLayers,
          ERHIResourceState::Undefined)
{
}

namespace
{
    // NRI v192's host-memory texture upload path operates in GENERAL layout and
    // returns the image in its host-write state. Record explicit barriers around
    // that operation so sampled views never observe a texture left in GENERAL.
    bool ExecuteTextureTransitionAndWait(
        FNRIDevice& Device,
        FNRITexture& Texture,
        uint32_t Subresource,
        ERHIResourceState Before,
        ERHIResourceState After)
    {
        TUniquePtr<IRHICommandAllocator> Allocator =
            Device.CreateCommandAllocator(ERHICommandQueueType::Graphics);
        if (!Allocator.IsValid())
            return false;

        TUniquePtr<IRHICommandList> CommandList =
            Device.CreateCommandList(ERHICommandQueueType::Graphics, *Allocator);
        TUniquePtr<IRHIFence> Fence = Device.CreateFence();
        IRHICommandQueue* Queue = Device.GetCommandQueue(ERHICommandQueueType::Graphics);
        if (!CommandList.IsValid() || !Fence.IsValid() || !Queue)
            return false;

        FRHIResourceBarrierDesc Barrier;
        Barrier.Resource = &Texture;
        Barrier.Before = Before;
        Barrier.After = After;
        Barrier.Subresource = Subresource;

        if (!CommandList->Begin())
            return false;
        if (!CommandList->ResourceBarrier(&Barrier, 1))
        {
            CommandList->End();
            return false;
        }
        if (!CommandList->End())
            return false;

        FRHIQueueSubmitDesc SubmitDesc;
        SubmitDesc.CommandLists.Add(CommandList.Get());
        FRHIQueueFencePoint Signal;
        Signal.Fence = Fence.Get();
        Signal.Value = 1;
        SubmitDesc.Signals.Add(Signal);

        if (!RHIIsSuccess(Queue->Submit(SubmitDesc)))
            return false;
        return RHIIsSuccess(Fence->Wait(1, UINT64_MAX));
    }
}

bool FNRITexture::Update(const FRHITextureRegion& Region, const void* Data, uint64_t DataSize)
{
    if (!IsValid() || !Data || !Region.IsValid() || Desc.SampleCount != 1
        || !RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::TransferDestination)
        || Region.MipLevel >= Desc.NumMips || Region.ArrayLayer >= Desc.ArrayLayers)
        return false;

    const uint32_t BytesPerPixel = GetFormatBytesPerPixel(Desc.Format);
    if (BytesPerPixel == 0)
        return false;

    const uint32_t Mip = Region.MipLevel;
    const uint32_t MipWidth = std::max(1u, Desc.Width >> std::min(Mip, 31u));
    const uint32_t MipHeight = std::max(1u, Desc.Height >> std::min(Mip, 31u));
    const uint32_t MipDepth = Desc.Dimension == ERHITextureDimension::Texture3D
        ? std::max(1u, Desc.Depth >> std::min(Mip, 31u)) : 1u;
    if (Region.X > MipWidth || Region.Width > MipWidth - Region.X
        || Region.Y > MipHeight || Region.Height > MipHeight - Region.Y
        || Region.Z > MipDepth || Region.Depth > MipDepth - Region.Z
        || (Desc.Dimension != ERHITextureDimension::Texture3D && (Region.Z != 0 || Region.Depth != 1)))
        return false;

    const uint64_t RowPitch = static_cast<uint64_t>(Region.Width) * BytesPerPixel;
    const uint64_t SlicePitch = RowPitch * Region.Height;
    if (RowPitch > UINT32_MAX || SlicePitch > UINT32_MAX
        || SlicePitch > UINT64_MAX / Region.Depth || SlicePitch * Region.Depth != DataSize)
        return false;

    auto* Queue = dynamic_cast<FNRIQueue*>(Device->GetCommandQueue(ERHICommandQueueType::Graphics));
    if (!Queue || !Queue->GetNative())
        return false;

    const uint32_t Subresource = Region.ArrayLayer * Desc.NumMips + Region.MipLevel;
    ERHIResourceState PreviousState = ERHIResourceState::Undefined;
    {
        std::lock_guard<std::mutex> Lock(Device->GetApiMutex());
        PreviousState = GetSubresourceState(Subresource);
    }

    // NRI's upload helper uses GENERAL layout. Transition the subresource before
    // upload so both Vulkan host-image-copy and staging-copy paths have a valid
    // source layout and wait for any earlier GPU reads/writes on the graphics queue.
    if (!ExecuteTextureTransitionAndWait(
            *Device, *this, Subresource, PreviousState, ERHIResourceState::HostWrite))
    {
        return false;
    }

    nri::UploadHostMemoryToTextureDesc Upload{};
    Upload.srcData = Data;
    Upload.dstTexture = Native;
    Upload.dstRegion.x = Region.X;
    Upload.dstRegion.y = Region.Y;
    Upload.dstRegion.z = Region.Z;
    Upload.dstRegion.width = Region.Width;
    Upload.dstRegion.height = Region.Height;
    Upload.dstRegion.depth = Region.Depth;
    Upload.dstRegion.mipOffset = Region.MipLevel;
    Upload.dstRegion.layerOffset = Region.ArrayLayer;
    Upload.dstRegion.planes = nri::PlaneBits::ALL;
    Upload.srcRowPitch = static_cast<uint32_t>(RowPitch);
    Upload.srcSlicePitch = static_cast<uint32_t>(SlicePitch);

    nri::Result UploadResult;
    {
        std::lock_guard<std::mutex> Lock(Device->GetApiMutex());
        UploadResult = Device->GetCore().UploadHostMemoryToTexture(*Queue->GetNative(), &Upload, 1);
    }

    // A newly populated shader-readable texture should be ready for sampling.
    // Resources that were already in use return to their prior state.
    const ERHIResourceState FinalState = PreviousState == ERHIResourceState::Undefined
        ? (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::ShaderResource)
            ? ERHIResourceState::ShaderResource : ERHIResourceState::Common)
        : PreviousState;
    if (UploadResult != nri::Result::SUCCESS)
    {
        ExecuteTextureTransitionAndWait(
            *Device, *this, Subresource, ERHIResourceState::HostWrite, PreviousState);
        return false;
    }

    return ExecuteTextureTransitionAndWait(
        *Device, *this, Subresource, ERHIResourceState::HostWrite, FinalState);
}

FNRITexture::~FNRITexture()
{
    if (Device && Native && bOwnsNative)
        Device->DeferTextureDestroy(Native);
}

FNRITextureView::FNRITextureView(FNRIDevice& InDevice, FNRITexture& InTexture,
    const FRHITextureViewDesc& InDesc)
    : Device(&InDevice), Texture(&InTexture), Desc(InDesc)
{
}

FNRITextureView::~FNRITextureView()
{
    if (!Device)
        return;
    nri::CoreInterface& Core = Device->GetCore();
    if (Device)
    {
        Device->DeferDescriptorDestroy(SampledDescriptor);
        Device->DeferDescriptorDestroy(StorageDescriptor);
        Device->DeferDescriptorDestroy(ColorDescriptor);
        Device->DeferDescriptorDestroy(DepthDescriptor);
    }
}

bool FNRITextureView::Initialize()
{
    if (!Device || !Texture || !Texture->IsValid() || !Desc.IsValid())
        return false;

    const FRHITextureDesc& TextureDesc = Texture->GetDesc();
    nri::TextureViewDesc ViewDesc{};
    ViewDesc.texture = Texture->GetNative();
    ViewDesc.format = ToNriFormat(Desc.Format == ERHIFormat::Unknown ? TextureDesc.Format : Desc.Format);
    ViewDesc.mipOffset = static_cast<nri::Dim_t>(Desc.BaseMipLevel);
    ViewDesc.mipNum = static_cast<nri::Dim_t>(Desc.MipLevelCount);
    ViewDesc.layerOffset = static_cast<nri::Dim_t>(Desc.BaseArrayLayer);
    ViewDesc.layerNum = static_cast<nri::Dim_t>(Desc.ArrayLayerCount);
    ViewDesc.sliceOffset = 0;
    ViewDesc.sliceNum = 1;
    ViewDesc.planes = nri::PlaneBits::ALL;
    ViewDesc.components.r = nri::ComponentSwizzle::IDENTITY;
    ViewDesc.components.g = nri::ComponentSwizzle::IDENTITY;
    ViewDesc.components.b = nri::ComponentSwizzle::IDENTITY;
    ViewDesc.components.a = nri::ComponentSwizzle::IDENTITY;

    if (RHIHasFlag(TextureDesc.UsageFlags, ERHITextureUsageFlags::ShaderResource))
    {
        ViewDesc.type = TextureDesc.Dimension == ERHITextureDimension::TextureCube
            ? (TextureDesc.ArrayLayers > 6 ? nri::TextureView::TEXTURE_CUBE_ARRAY : nri::TextureView::TEXTURE_CUBE)
            : (TextureDesc.ArrayLayers > 1 ? nri::TextureView::TEXTURE_ARRAY : nri::TextureView::TEXTURE);
        if (Device->GetCore().CreateTextureView(ViewDesc, SampledDescriptor) != nri::Result::SUCCESS)
            return false;
    }

    if (RHIHasFlag(TextureDesc.UsageFlags, ERHITextureUsageFlags::Storage))
    {
        ViewDesc.type = TextureDesc.ArrayLayers > 1
            ? nri::TextureView::STORAGE_TEXTURE_ARRAY
            : nri::TextureView::STORAGE_TEXTURE;
        if (Device->GetCore().CreateTextureView(ViewDesc, StorageDescriptor) != nri::Result::SUCCESS)
            return false;
    }

    if (RHIHasFlag(TextureDesc.UsageFlags, ERHITextureUsageFlags::RenderTarget))
    {
        ViewDesc.type = nri::TextureView::COLOR_ATTACHMENT;
        if (Device->GetCore().CreateTextureView(ViewDesc, ColorDescriptor) != nri::Result::SUCCESS)
            return false;
    }

    if (RHIHasFlag(TextureDesc.UsageFlags, ERHITextureUsageFlags::DepthStencil))
    {
        ViewDesc.type = nri::TextureView::DEPTH_STENCIL_ATTACHMENT;
        if (Device->GetCore().CreateTextureView(ViewDesc, DepthDescriptor) != nri::Result::SUCCESS)
            return false;
    }

    return SampledDescriptor || StorageDescriptor || ColorDescriptor || DepthDescriptor;
}

bool FNRITextureView::IsValid() const
{
    return Device && Texture && Texture->IsValid()
        && (SampledDescriptor || StorageDescriptor || ColorDescriptor || DepthDescriptor);
}

FNRISampler::~FNRISampler()
{
    if (Device && Native)
        Device->DeferDescriptorDestroy(Native);
}

FNRIPipelineLayout::~FNRIPipelineLayout()
{
    if (Device && Native)
        Device->DeferPipelineLayoutDestroy(Native);
}

bool FNRIPipelineLayout::Initialize(const TArray<IRHIResourceLayout*>& InLayouts)
{
    if (!Device || !Device->IsInitialized())
        return false;

    constexpr uint32_t RootRegisterSpace = 0;

    SpaceLayouts.clear();
    RootBindings.clear();
    NativeSetCount = 0;

    struct FOrderedLayout
    {
        uint32_t RegisterSpace = 0;
        FNRIResourceLayout* Layout = nullptr;
    };
    std::vector<FOrderedLayout> Ordered;
    Ordered.reserve(static_cast<size_t>(InLayouts.Num()));
    for (int32_t LayoutIndex = 0; LayoutIndex < InLayouts.Num(); ++LayoutIndex)
    {
        auto* Layout = dynamic_cast<FNRIResourceLayout*>(InLayouts[LayoutIndex]);
        if (!Layout || !Layout->IsValid())
            return false;

        const uint32_t RegisterSpace = Layout->GetDesc().RegisterSpace;
        for (const FOrderedLayout& Existing : Ordered)
        {
            if (Existing.RegisterSpace == RegisterSpace)
            {
                TELOS_LOG(LogCore, Error,
                    "[RHI/NRI] Pipeline layout received multiple RHI layouts for register space {}.",
                    RegisterSpace);
                return false;
            }
        }
        Ordered.push_back({RegisterSpace, Layout});
    }
    std::sort(Ordered.begin(), Ordered.end(),
        [](const FOrderedLayout& A, const FOrderedLayout& B)
        {
            return A.RegisterSpace < B.RegisterSpace;
        });

    SpaceLayouts.reserve(Ordered.size());
    std::vector<nri::RootDescriptorDesc> RootDescriptors;
    for (const FOrderedLayout& Entry : Ordered)
    {
        const TArray<FRHIResourceBindingDesc>& Bindings = Entry.Layout->GetDesc().Bindings;
        if (Bindings.IsEmpty())
            continue;

        SpaceLayouts.emplace_back();
        FSpaceLayout& SpaceLayout = SpaceLayouts.back();
        SpaceLayout.RegisterSpace = Entry.RegisterSpace;
        SpaceLayout.Layout = Entry.Layout;
        SpaceLayout.Ranges.reserve(static_cast<size_t>(Bindings.Num()));
        SpaceLayout.RangeIndices.resize(
            static_cast<size_t>(Bindings.Num()), std::numeric_limits<uint32_t>::max());

        bool bHasDynamicBinding = false;
        bool bHasDescriptorRanges = false;
        for (int32_t BindingIndex = 0; BindingIndex < Bindings.Num(); ++BindingIndex)
        {
            const FRHIResourceBindingDesc& Binding = Bindings[BindingIndex];
            if (Binding.RegisterSpace != Entry.RegisterSpace)
            {
                TELOS_LOG(LogCore, Error,
                    "[RHI/NRI] Binding '{}' space {} does not match its layout space {}.",
                    Binding.Name.CStr(), Binding.RegisterSpace, Entry.RegisterSpace);
                return false;
            }
            if (Binding.ArrayCount != 1)
                return false;

            if (Binding.bDynamicOffset)
            {
                if (Binding.Type != ERHIResourceBindingType::ConstantBuffer)
                    return false;
                if (Entry.RegisterSpace != RootRegisterSpace)
                {
                    TELOS_LOG(LogCore, Error,
                        "[RHI/NRI] Dynamic binding '{}' is in register space {}, but this backend "
                        "only supports dynamic root descriptors in root space {}.",
                        Binding.Name.CStr(), Entry.RegisterSpace, RootRegisterSpace);
                    return false;
                }
                nri::RootDescriptorDesc Root{};
                Root.registerIndex = Binding.Binding;
                Root.descriptorType = nri::DescriptorType::CONSTANT_BUFFER;
                Root.shaderStages = ToNriStageMask(Binding.StageMask);
                const uint32_t RootIndex = static_cast<uint32_t>(RootDescriptors.size());
                RootDescriptors.push_back(Root);
                RootBindings.push_back({Entry.RegisterSpace, Binding.Binding, RootIndex});
                bHasDynamicBinding = true;
                continue;
            }

            nri::DescriptorRangeDesc Range{};
            Range.baseRegisterIndex = Binding.Binding;
            Range.descriptorNum = Binding.ArrayCount;
            Range.descriptorType = ToNriDescriptorType(Binding);
            Range.shaderStages = ToNriStageMask(Binding.StageMask);
            Range.flags = nri::DescriptorRangeBits::NONE;
            SpaceLayout.RangeIndices[static_cast<size_t>(BindingIndex)] =
                static_cast<uint32_t>(SpaceLayout.Ranges.size());
            SpaceLayout.Ranges.push_back(Range);
            bHasDescriptorRanges = true;
        }

        if (bHasDynamicBinding && bHasDescriptorRanges)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI] Register space {} mixes dynamic root descriptors with descriptor-set ranges; "
                "a space must use one binding model.",
                Entry.RegisterSpace);
            return false;
        }
    }

    // PipelineLayoutDesc::descriptorSets is indexed by NRI's setIndex. Empty
    // spaces (for example a root-only dynamic-constant-buffer space) are
    // omitted; NRI handles register-space gaps itself.
    std::vector<nri::DescriptorSetDesc> Sets;
    Sets.reserve(SpaceLayouts.size());
    for (FSpaceLayout& SpaceLayout : SpaceLayouts)
    {
        if (SpaceLayout.Ranges.empty())
            continue;
        if (!RootDescriptors.empty() && SpaceLayout.RegisterSpace == RootRegisterSpace)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI] Register space {} is used by both root descriptors and a descriptor set.",
                RootRegisterSpace);
            return false;
        }

        SpaceLayout.NativeSetIndex = static_cast<uint32_t>(Sets.size());
        nri::DescriptorSetDesc Set{};
        Set.registerSpace = SpaceLayout.RegisterSpace;
        Set.ranges = SpaceLayout.Ranges.data();
        Set.rangeNum = static_cast<uint32_t>(SpaceLayout.Ranges.size());
        Sets.push_back(Set);
    }
    NativeSetCount = static_cast<uint32_t>(Sets.size());

    nri::PipelineLayoutDesc Desc{};
    // Shaders are authored and lowered against exact engine (space, binding)
    // pairs, so disable global SPIR-V binding offsets in NRI's Vulkan backend.
    Desc.flags = nri::PipelineLayoutBits::IGNORE_GLOBAL_SPIRV_OFFSETS;
    Desc.rootRegisterSpace = RootRegisterSpace;
    Desc.shaderStages = nri::StageBits::ALL_SHADERS;
    Desc.rootDescriptors = RootDescriptors.empty() ? nullptr : RootDescriptors.data();
    Desc.rootDescriptorNum = static_cast<uint32_t>(RootDescriptors.size());
    Desc.descriptorSets = Sets.empty() ? nullptr : Sets.data();
    Desc.descriptorSetNum = static_cast<uint32_t>(Sets.size());

    return Device->GetCore().CreatePipelineLayout(*Device->GetNative(), Desc, Native) == nri::Result::SUCCESS
        && Native != nullptr;
}

uint32_t FNRIPipelineLayout::FindRangeIndex(uint32_t RegisterSpace, uint32_t Binding) const
{
    for (const FSpaceLayout& SpaceLayout : SpaceLayouts)
    {
        if (SpaceLayout.RegisterSpace != RegisterSpace || !SpaceLayout.Layout)
            continue;
        const TArray<FRHIResourceBindingDesc>& Bindings = SpaceLayout.Layout->GetDesc().Bindings;
        for (int32_t Index = 0; Index < Bindings.Num(); ++Index)
            if (Bindings[Index].Binding == Binding)
                return SpaceLayout.RangeIndices[static_cast<size_t>(Index)];
        return std::numeric_limits<uint32_t>::max();
    }
    return std::numeric_limits<uint32_t>::max();
}

uint32_t FNRIPipelineLayout::FindRootDescriptorIndex(
    uint32_t RegisterSpace, uint32_t Binding) const
{
    for (const FRootBinding& Root : RootBindings)
        if (Root.RegisterSpace == RegisterSpace && Root.Binding == Binding)
            return Root.RootDescriptorIndex;
    return std::numeric_limits<uint32_t>::max();
}

bool FNRIPipelineLayout::HasDescriptorRanges(uint32_t RegisterSpace) const
{
    for (const FSpaceLayout& SpaceLayout : SpaceLayouts)
        if (SpaceLayout.RegisterSpace == RegisterSpace)
            return !SpaceLayout.Ranges.empty();
    return false;
}

FNRIResourceLayout* FNRIPipelineLayout::GetResourceLayout(uint32_t RegisterSpace) const
{
    for (const FSpaceLayout& SpaceLayout : SpaceLayouts)
        if (SpaceLayout.RegisterSpace == RegisterSpace)
            return SpaceLayout.Layout;
    return nullptr;
}

bool FNRIPipelineLayout::GetNativeSetIndex(
    uint32_t RegisterSpace, uint32_t& OutSetIndex) const
{
    for (const FSpaceLayout& SpaceLayout : SpaceLayouts)
    {
        if (SpaceLayout.RegisterSpace != RegisterSpace)
            continue;
        if (SpaceLayout.NativeSetIndex == std::numeric_limits<uint32_t>::max())
            return false;
        OutSetIndex = SpaceLayout.NativeSetIndex;
        return true;
    }
    return false;
}

FNRIGraphicsPipeline::FNRIGraphicsPipeline(FNRIDevice& InDevice, nri::Pipeline* InNative,
    const FRHIGraphicsPipelineDesc& InDesc, TUniquePtr<FNRIPipelineLayout>&& InLayout)
    : Device(&InDevice), Native(InNative), Desc(InDesc), Layout(eastl::move(InLayout))
{
}

FNRIGraphicsPipeline::~FNRIGraphicsPipeline()
{
    if (Device && Native)
        Device->DeferPipelineDestroy(Native);
    Native = nullptr;
    Layout.Reset();
}

FNRIComputePipeline::FNRIComputePipeline(FNRIDevice& InDevice, nri::Pipeline* InNative,
    const FRHIComputePipelineDesc& InDesc, TUniquePtr<FNRIPipelineLayout>&& InLayout)
    : Device(&InDevice), Native(InNative), Desc(InDesc), Layout(eastl::move(InLayout))
{
}

FNRIComputePipeline::~FNRIComputePipeline()
{
    if (Device && Native)
        Device->DeferPipelineDestroy(Native);
    Native = nullptr;
    Layout.Reset();
}

bool FNRIFramebuffer::IsValid() const
{
    if (!Device || !Desc.IsValid())
        return false;
    const auto MatchesFramebuffer = [this](const FNRITextureView& View)
    {
        const FRHITextureViewDesc& ViewDesc = View.GetDesc();
        const FRHITextureDesc& TextureDesc = View.GetTexture().GetDesc();
        const uint32_t Shift = std::min(ViewDesc.BaseMipLevel, 31u);
        return ViewDesc.MipLevelCount == 1
            && TextureDesc.SampleCount == Desc.SampleCount
            && std::max(1u, TextureDesc.Width >> Shift) == Desc.Width
            && std::max(1u, TextureDesc.Height >> Shift) == Desc.Height;
    };
    for (IRHITextureView* View : Desc.ColorAttachments)
    {
        auto* NriView = dynamic_cast<FNRITextureView*>(View);
        if (!NriView || NriView->GetDevice() != Device || !NriView->GetColorAttachmentDescriptor()
            || !MatchesFramebuffer(*NriView))
            return false;
    }
    if (Desc.DepthStencilAttachment)
    {
        auto* NriView = dynamic_cast<FNRITextureView*>(Desc.DepthStencilAttachment);
        if (!NriView || NriView->GetDevice() != Device || !NriView->GetDepthStencilAttachmentDescriptor()
            || !MatchesFramebuffer(*NriView))
            return false;
    }
    return true;
}

FNRIFence::~FNRIFence()
{
    if (Device && Native && bOwnsNative)
        Device->GetCore().DestroyFence(Native);
}

ERHIResult FNRIFence::Wait(uint64_t Value, uint64_t TimeoutNanoseconds)
{
    if (!Device || !Native)
        return ERHIResult::Failure;
    if (Type == ERHIFenceType::Binary)
        return ERHIResult::Unsupported;

    const uint64_t DiagnosticSample =
        GNRIRequestWaitDiagnosticCounter.fetch_add(1, std::memory_order_relaxed) + 1;
    const bool bCaptureDiagnostics = (DiagnosticSample % 120u) == 1u;
    const double WaitStartSeconds =
        bCaptureDiagnostics ? FPlatformTime::Seconds() : 0.0;

    uint64_t CompletedBeforeWait = 0;
    bool bHasCompletedBeforeWait = false;
    bool bNativeWaitPerformed = false;
    double NativeWaitMilliseconds = 0.0;
    uint32_t CollectionCallCount = 0;
    FDeferredCollectionDiagnostics CollectionDiagnostics;

    const auto Complete = [this, Value, bCaptureDiagnostics, &CompletedBeforeWait,
        &bHasCompletedBeforeWait, &CollectionCallCount, &CollectionDiagnostics]()
    {
        const uint64_t CompletedValue = GetCompletedValue();
        if (!bHasCompletedBeforeWait)
        {
            CompletedBeforeWait = CompletedValue;
            bHasCompletedBeforeWait = true;
        }
        if (CompletedValue < Value)
            return false;

        const FDeferredCollectionDiagnostics CurrentCollection =
            Device->CollectDeferredResources(bCaptureDiagnostics);
        if (bCaptureDiagnostics)
        {
            ++CollectionCallCount;
            CollectionDiagnostics.MutexWaitMilliseconds +=
                CurrentCollection.MutexWaitMilliseconds;
            CollectionDiagnostics.CollectionMilliseconds +=
                CurrentCollection.CollectionMilliseconds;
            CollectionDiagnostics.ObjectsExamined += CurrentCollection.ObjectsExamined;
            CollectionDiagnostics.ObjectsDestroyed += CurrentCollection.ObjectsDestroyed;
        }
        return true;
    };

    const auto PublishWait = [Value, TimeoutNanoseconds, DiagnosticSample, FenceType = Type,
        bCaptureDiagnostics, WaitStartSeconds, &CompletedBeforeWait, &bNativeWaitPerformed,
        &NativeWaitMilliseconds, &CollectionCallCount, &CollectionDiagnostics](ERHIResult Result)
    {
        if (!bCaptureDiagnostics)
            return;

        FDashboardRHIFenceTelemetry Metrics;
        Metrics.Sample = DiagnosticSample;
        Metrics.Value = Value;
        Metrics.CompletedBeforeWait = CompletedBeforeWait;
        Metrics.TimeoutNanoseconds = TimeoutNanoseconds;
        Metrics.DeferredExamined = CollectionDiagnostics.ObjectsExamined;
        Metrics.DeferredDestroyed = CollectionDiagnostics.ObjectsDestroyed;
        Metrics.FenceType = static_cast<uint32_t>(FenceType);
        Metrics.CollectionCalls = CollectionCallCount;
        Metrics.Result = static_cast<uint32_t>(Result);
        Metrics.bNativeWait = bNativeWaitPerformed;
        Metrics.NativeWaitMilliseconds = NativeWaitMilliseconds;
        Metrics.CollectionMutexWaitMilliseconds = CollectionDiagnostics.MutexWaitMilliseconds;
        Metrics.CollectionMilliseconds = CollectionDiagnostics.CollectionMilliseconds;
        Metrics.TotalMilliseconds = (FPlatformTime::Seconds() - WaitStartSeconds) * 1000.0;
        FConsoleDashboard::Get().PublishRHIFenceTelemetry(Metrics);
    };

    if (Complete())
    {
        PublishWait(ERHIResult::Success);
        return ERHIResult::Success;
    }
    if (TimeoutNanoseconds == 0)
    {
        PublishWait(ERHIResult::Timeout);
        return ERHIResult::Timeout;
    }
    if (TimeoutNanoseconds == std::numeric_limits<uint64_t>::max())
    {
        bNativeWaitPerformed = true;
        const double NativeWaitStartSeconds =
            bCaptureDiagnostics ? FPlatformTime::Seconds() : 0.0;
        Device->GetCore().Wait(*Native, Value);
        if (bCaptureDiagnostics)
            NativeWaitMilliseconds =
                (FPlatformTime::Seconds() - NativeWaitStartSeconds) * 1000.0;

        const ERHIResult Result = Complete()
            ? ERHIResult::Success : ERHIResult::Failure;
        PublishWait(Result);
        return Result;
    }

    const uint64_t StartNanoseconds = FPlatformTime::Nanoseconds64();
    const uint64_t MaxTimeoutNanoseconds =
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    const uint64_t Timeout = std::min(TimeoutNanoseconds, MaxTimeoutNanoseconds);
    while (FPlatformTime::Nanoseconds64() - StartNanoseconds < Timeout)
    {
        if (Complete())
        {
            PublishWait(ERHIResult::Success);
            return ERHIResult::Success;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const ERHIResult Result = Complete()
        ? ERHIResult::Success : ERHIResult::Timeout;
    PublishWait(Result);
    return Result;
}

uint64_t FNRIFence::GetCompletedValue() const
{
    return Device && Native && Type == ERHIFenceType::Timeline
        ? Device->GetCore().GetFenceValue(*Native) : 0;
}

FNRICommandAllocator::~FNRICommandAllocator()
{
    if (Device && Native)
        Device->GetCore().DestroyCommandAllocator(Native);
}

bool FNRICommandAllocator::Reset()
{
    if (!Device || !Native)
        return false;
    Device->GetCore().ResetCommandAllocator(*Native);
    return true;
}

ERHIResult FNRIQueue::Submit(const FRHIQueueSubmitDesc& Desc)
{
    if (!Device || !Native)
        return ERHIResult::Failure;

    std::vector<nri::CommandBuffer*> CommandBuffers;
    std::vector<FNRICommandList*> RecordedCommandLists;
    std::vector<nri::FenceSubmitDesc> Waits;
    std::vector<nri::FenceSubmitDesc> Signals;
    CommandBuffers.reserve(static_cast<size_t>(Desc.CommandLists.Num()));
    RecordedCommandLists.reserve(static_cast<size_t>(Desc.CommandLists.Num()));
    Waits.reserve(static_cast<size_t>(Desc.Waits.Num()));
    Signals.reserve(static_cast<size_t>(Desc.Signals.Num()) + 1u);

    for (IRHICommandList* CommandList : Desc.CommandLists)
    {
        auto* NriCommandList = dynamic_cast<FNRICommandList*>(CommandList);
        if (!NriCommandList || NriCommandList->GetDevice() != Device
            || NriCommandList->GetQueueType() != Type
            || !NriCommandList->GetNative() || !NriCommandList->IsExecutable())
            return ERHIResult::Failure;
        CommandBuffers.push_back(NriCommandList->GetNative());
        RecordedCommandLists.push_back(NriCommandList);
    }

    for (const FRHIQueueFencePoint& Point : Desc.Waits)
    {
        auto* Fence = dynamic_cast<FNRIFence*>(Point.Fence);
        if (!Fence || Fence->GetDevice() != Device || !Fence->GetNative())
            return ERHIResult::Failure;
        if (Fence->GetType() == ERHIFenceType::Binary && Point.Value != 0)
            return ERHIResult::Failure;
        nri::FenceSubmitDesc NativeWait{};
        NativeWait.fence = Fence->GetNative();
        NativeWait.value = Point.Value;
        NativeWait.stages = nri::StageBits::ALL;
        Waits.push_back(NativeWait);
    }

    for (const FRHIQueueFencePoint& Point : Desc.Signals)
    {
        auto* Fence = dynamic_cast<FNRIFence*>(Point.Fence);
        if (!Fence || Fence->GetDevice() != Device || !Fence->GetNative())
            return ERHIResult::Failure;
        nri::FenceSubmitDesc NativeSignal{};
        NativeSignal.fence = Fence->GetNative();
        NativeSignal.value = Point.Value;
        NativeSignal.stages = nri::StageBits::ALL;
        Signals.push_back(NativeSignal);
    }

    std::lock_guard<std::mutex> Lock(Device->ApiMutex);
    for (int32_t Index = 0; Index < Desc.Signals.Num(); ++Index)
    {
        const FRHIQueueFencePoint& Point = Desc.Signals[Index];
        auto* Fence = dynamic_cast<FNRIFence*>(Point.Fence);
        for (int32_t Earlier = 0; Earlier < Index; ++Earlier)
        {
            if (Desc.Signals[Earlier].Fence == Point.Fence)
                return ERHIResult::Failure;
        }
        if (Fence->GetType() == ERHIFenceType::Binary)
        {
            if (Point.Value != 0)
                return ERHIResult::Failure;
            continue;
        }
        if (!Fence->CanQueueSignal(Point.Value))
            return ERHIResult::Failure;
    }

    // Add the backend's own queue timeline signal to every successful submit.
    // This gives deferred native objects a precise completion point without
    // requiring a device-wide wait or changing the public RHI submit contract.
    FNRIFence* QueueRetirementFence = Device->GetQueueRetirementFence(Type);
    const uint64_t QueueRetirementValue = Device->GetNextQueueRetirementValue(Type);
    const bool bSignalQueueRetirement = QueueRetirementFence && QueueRetirementValue != 0;
    if (bSignalQueueRetirement)
    {
        if (!QueueRetirementFence->CanQueueSignal(QueueRetirementValue))
            return ERHIResult::Failure;
        nri::FenceSubmitDesc NativeSignal{};
        NativeSignal.fence = QueueRetirementFence->GetNative();
        NativeSignal.value = QueueRetirementValue;
        NativeSignal.stages = nri::StageBits::ALL;
        Signals.push_back(NativeSignal);
    }

    nri::QueueSubmitDesc SubmitDesc{};
    SubmitDesc.waitFences = Waits.empty() ? nullptr : Waits.data();
    SubmitDesc.waitFenceNum = static_cast<uint32_t>(Waits.size());
    SubmitDesc.commandBuffers = CommandBuffers.empty() ? nullptr : CommandBuffers.data();
    SubmitDesc.commandBufferNum = static_cast<uint32_t>(CommandBuffers.size());
    SubmitDesc.signalFences = Signals.empty() ? nullptr : Signals.data();
    SubmitDesc.signalFenceNum = static_cast<uint32_t>(Signals.size());

    const ERHIResult Result = ToRHIResult(Device->GetCore().QueueSubmit(*Native, SubmitDesc));
    if (RHIIsSuccess(Result))
    {
        for (FNRICommandList* CommandList : RecordedCommandLists)
            CommandList->CommitPendingTextureStates();

        for (const FRHIQueueFencePoint& Point : Desc.Signals)
        {
            auto* Fence = static_cast<FNRIFence*>(Point.Fence);
            if (Fence->GetType() == ERHIFenceType::Timeline)
                Fence->MarkQueuedSignal(Point.Value);
        }

        if (bSignalQueueRetirement)
        {
            QueueRetirementFence->MarkQueuedSignal(QueueRetirementValue);
            Device->CommitQueueRetirementValue(Type, QueueRetirementValue);
        }
        Device->CollectDeferredResourcesLocked();
    }
    return Result;
}

ERHIResult FNRIQueue::WaitIdle()
{
    if (!Device || !Native)
        return ERHIResult::Failure;
    std::lock_guard<std::mutex> Lock(Device->ApiMutex);
    const ERHIResult Result = ToRHIResult(Device->GetCore().QueueWaitIdle(Native));
    if (RHIIsSuccess(Result))
        Device->CollectDeferredResourcesLocked();
    return Result;
}

FNRICommandList::FNRICommandList(FNRIDevice& InDevice, nri::CommandBuffer* InNative,
    FNRICommandAllocator& InAllocator, nri::DescriptorPool* InDescriptorPool)
    : Device(&InDevice), Native(InNative), Allocator(&InAllocator), DescriptorPool(InDescriptorPool)
{
}

FNRICommandList::~FNRICommandList()
{
    if (Device)
    {
        // The command-list owner must wait for its submission fence before
        // releasing this object. Do not turn destruction into a device-wide stall:
        // render and compute passes already own the fence that protects this list.
        std::lock_guard<std::mutex> Lock(Device->GetApiMutex());
        for (nri::Descriptor* Descriptor : OwnedBufferViews)
            if (Descriptor)
                Device->GetCore().DestroyDescriptor(Descriptor);
        OwnedBufferViews.clear();

        if (Native)
            Device->GetCore().DestroyCommandBuffer(Native);
        if (DescriptorPool)
            Device->DestroyCommandDescriptorPool(DescriptorPool);
    }
    Native = nullptr;
    DescriptorPool = nullptr;
}

bool FNRICommandList::Begin()
{
    if (!Device || !Native || bRecording || bRenderPass)
        return false;

    // Copy command lists cannot bind descriptor heaps, so they carry no pool.
    const bool bUsesDescriptors = GetQueueType() != ERHICommandQueueType::Copy;
    if (bUsesDescriptors && !DescriptorPool)
        return false;

    // The caller waits for this command list's prior submission before reuse.
    // Retire its buffer views and descriptor sets only at this safe reuse point.
    for (nri::Descriptor* Descriptor : OwnedBufferViews)
        if (Descriptor)
            Device->GetCore().DestroyDescriptor(Descriptor);
    OwnedBufferViews.clear();
    DynamicBufferViews.clear();
    RootDescriptorStates.clear();
    NativeBindingSets.clear();
    PendingTextureStates.clear();
    BoundDescriptorSets.Empty();
    Device->ResetCommandDescriptorPool(DescriptorPool);

    if (Device->GetCore().BeginCommandBuffer(*Native, bUsesDescriptors ? DescriptorPool : nullptr)
        != nri::Result::SUCCESS)
        return false;
    CurrentLayout = nullptr;
    bRecording = true;
    bExecutable = false;
    return true;
}

bool FNRICommandList::End()
{
    if (!Device || !Native || !bRecording || bRenderPass)
        return false;
    const nri::Result Result = Device->GetCore().EndCommandBuffer(*Native);
    bRecording = false;
    CurrentLayout = nullptr;
    bExecutable = Result == nri::Result::SUCCESS;
    return Result == nri::Result::SUCCESS;
}

void FNRICommandList::CommitPendingTextureStates()
{
    for (const FPendingTextureState& Pending : PendingTextureStates)
        if (Pending.Texture)
            Pending.Texture->SetSubresourceState(Pending.Subresource, Pending.State);
    PendingTextureStates.clear();
}

bool FNRICommandList::BeginRenderPass(const FRHIRenderPassDesc& Desc)
{
    if (!Device || !Native || !bRecording || bRenderPass || !Desc.IsValid())
        return false;

    auto* Framebuffer = dynamic_cast<FNRIFramebuffer*>(Desc.Framebuffer);
    if (!Framebuffer || !Framebuffer->IsValid() || Framebuffer->GetDevice() != Device)
        return false;

    const FRHIFramebufferDesc& FramebufferDesc = Framebuffer->GetDesc();
    const FRHIRect& RenderArea = Desc.RenderArea;
    if (RenderArea.X < 0 || RenderArea.Y < 0
        || static_cast<uint64_t>(RenderArea.X) + RenderArea.Width > FramebufferDesc.Width
        || static_cast<uint64_t>(RenderArea.Y) + RenderArea.Height > FramebufferDesc.Height)
        return false;

    const bool bFullRenderArea = RenderArea.X == 0 && RenderArea.Y == 0
        && RenderArea.Width == FramebufferDesc.Width
        && RenderArea.Height == FramebufferDesc.Height;
    bool bNeedsRectColorClear = false;
    for (int32_t Index = 0; Index < FramebufferDesc.ColorAttachments.Num(); ++Index)
    {
        const FRHIColorAttachmentOps Ops = Index < Desc.ColorAttachments.Num()
            ? Desc.ColorAttachments[Index] : FRHIColorAttachmentOps{};
        bNeedsRectColorClear |= !bFullRenderArea
            && Ops.LoadOp == ERHIAttachmentLoadOp::Clear;
    }
    const bool bNeedsRectDepthClear = !bFullRenderArea
        && FramebufferDesc.DepthStencilAttachment
        && Desc.DepthStencil.DepthLoadOp == ERHIAttachmentLoadOp::Clear;
    const bool bNeedsRectStencilClear = !bFullRenderArea
        && FramebufferDesc.DepthStencilAttachment
        && Desc.DepthStencil.StencilLoadOp == ERHIAttachmentLoadOp::Clear;

    const nri::DeviceDesc& NativeDeviceDesc =
        Device->GetCore().GetDeviceDesc(*Device->GetNative());
    if ((bNeedsRectColorClear && !NativeDeviceDesc.features.rectColorClears)
        || ((bNeedsRectDepthClear || bNeedsRectStencilClear)
            && !NativeDeviceDesc.features.rectDepthStencilClears))
    {
        TELOS_LOG(LogCore, Error,
            "[RHI/NRI] The device does not support the rectangular attachment clear requested for render area ({}, {}, {}x{}).",
            RenderArea.X, RenderArea.Y, RenderArea.Width, RenderArea.Height);
        return false;
    }

    std::vector<nri::ClearAttachmentDesc> RectClears;
    RectClears.reserve(static_cast<size_t>(FramebufferDesc.ColorAttachments.Num()) + 1);
    std::vector<nri::AttachmentDesc> Colors;
    Colors.reserve(static_cast<size_t>(FramebufferDesc.ColorAttachments.Num()));
    for (int32_t Index = 0; Index < FramebufferDesc.ColorAttachments.Num(); ++Index)
    {
        auto* View = dynamic_cast<FNRITextureView*>(FramebufferDesc.ColorAttachments[Index]);
        if (!View || View->GetDevice() != Device || !View->GetColorAttachmentDescriptor())
            return false;
        nri::AttachmentDesc Attachment{};
        Attachment.descriptor = View->GetColorAttachmentDescriptor();
        const FRHIColorAttachmentOps Ops = Index < Desc.ColorAttachments.Num()
            ? Desc.ColorAttachments[Index] : FRHIColorAttachmentOps{};
        if (Ops.LoadOp == ERHIAttachmentLoadOp::Discard)
            return false;

        const bool bClearInRect = !bFullRenderArea
            && Ops.LoadOp == ERHIAttachmentLoadOp::Clear;
        Attachment.loadOp = Ops.LoadOp == ERHIAttachmentLoadOp::Clear && !bClearInRect
            ? nri::LoadOp::CLEAR : nri::LoadOp::LOAD;
        Attachment.storeOp = Ops.StoreOp == ERHIAttachmentStoreOp::Store
            ? nri::StoreOp::STORE : nri::StoreOp::DISCARD;
        Attachment.clearValue.color.f = {
            Ops.ClearValue.R, Ops.ClearValue.G, Ops.ClearValue.B, Ops.ClearValue.A };
        Colors.push_back(Attachment);

        if (bClearInRect)
        {
            nri::ClearAttachmentDesc Clear{};
            Clear.value.color.f = {
                Ops.ClearValue.R, Ops.ClearValue.G, Ops.ClearValue.B, Ops.ClearValue.A };
            Clear.planes = nri::PlaneBits::COLOR;
            Clear.colorAttachmentIndex = static_cast<uint8_t>(Index);
            RectClears.push_back(Clear);
        }
    }

    nri::RenderingDesc NativeDesc{};
    NativeDesc.colors = Colors.empty() ? nullptr : Colors.data();
    NativeDesc.colorNum = static_cast<uint32_t>(Colors.size());

    if (FramebufferDesc.DepthStencilAttachment)
    {
        if (Desc.DepthStencil.DepthLoadOp == ERHIAttachmentLoadOp::Discard)
            return false;

        auto* DepthView = dynamic_cast<FNRITextureView*>(FramebufferDesc.DepthStencilAttachment);
        if (!DepthView || DepthView->GetDevice() != Device || !DepthView->GetDepthStencilAttachmentDescriptor())
            return false;

        const bool bClearDepthInRect = bNeedsRectDepthClear;
        const bool bClearStencilInRect = bNeedsRectStencilClear;
        NativeDesc.depth.descriptor = DepthView->GetDepthStencilAttachmentDescriptor();
        NativeDesc.depth.loadOp = Desc.DepthStencil.DepthLoadOp == ERHIAttachmentLoadOp::Clear
            && !bClearDepthInRect ? nri::LoadOp::CLEAR : nri::LoadOp::LOAD;
        NativeDesc.depth.storeOp = Desc.DepthStencil.DepthStoreOp == ERHIAttachmentStoreOp::Store
            ? nri::StoreOp::STORE : nri::StoreOp::DISCARD;
        NativeDesc.depth.clearValue.depthStencil.depth = Desc.DepthStencil.ClearDepth;

        if (Desc.DepthStencil.StencilLoadOp != ERHIAttachmentLoadOp::Discard)
        {
            NativeDesc.stencil.descriptor = DepthView->GetDepthStencilAttachmentDescriptor();
            NativeDesc.stencil.loadOp = Desc.DepthStencil.StencilLoadOp == ERHIAttachmentLoadOp::Clear
                && !bClearStencilInRect ? nri::LoadOp::CLEAR : nri::LoadOp::LOAD;
            NativeDesc.stencil.storeOp = Desc.DepthStencil.StencilStoreOp == ERHIAttachmentStoreOp::Store
                ? nri::StoreOp::STORE : nri::StoreOp::DISCARD;
            NativeDesc.stencil.clearValue.depthStencil.stencil = Desc.DepthStencil.ClearStencil;
        }

        if (bClearDepthInRect || bClearStencilInRect)
        {
            nri::ClearAttachmentDesc Clear{};
            Clear.value.depthStencil.depth = Desc.DepthStencil.ClearDepth;
            Clear.value.depthStencil.stencil = Desc.DepthStencil.ClearStencil;
            Clear.planes = bClearDepthInRect
                ? nri::PlaneBits::DEPTH : nri::PlaneBits::STENCIL;
            if (bClearDepthInRect && bClearStencilInRect)
                Clear.planes = Clear.planes | nri::PlaneBits::STENCIL;
            RectClears.push_back(Clear);
        }
    }

    if (!RectClears.empty()
        && (RenderArea.X > std::numeric_limits<int16_t>::max()
            || RenderArea.Y > std::numeric_limits<int16_t>::max()
            || RenderArea.Width > std::numeric_limits<nri::Dim_t>::max()
            || RenderArea.Height > std::numeric_limits<nri::Dim_t>::max()))
        return false;

    Device->GetCore().CmdBeginRendering(*Native, NativeDesc);
    if (!RectClears.empty())
    {
        nri::Rect ClearRect{};
        ClearRect.x = static_cast<int16_t>(RenderArea.X);
        ClearRect.y = static_cast<int16_t>(RenderArea.Y);
        ClearRect.width = static_cast<nri::Dim_t>(RenderArea.Width);
        ClearRect.height = static_cast<nri::Dim_t>(RenderArea.Height);
        Device->GetCore().CmdClearAttachments(
            *Native, RectClears.data(), static_cast<uint32_t>(RectClears.size()),
            &ClearRect, 1);
    }
    BoundDescriptorSets.Empty();
    bRenderPass = true;
    return true;
}
bool FNRICommandList::EndRenderPass()
{
    if (!Device || !Native || !bRecording || !bRenderPass)
        return false;
    Device->GetCore().CmdEndRendering(*Native);
    bRenderPass = false;
    return true;
}

bool FNRICommandList::SetGraphicsPipeline(IRHIGraphicsPipeline& Pipeline)
{
    if (!Device || !Native || !bRecording || bRenderPass == false)
        return false;
    auto* NriPipeline = dynamic_cast<FNRIGraphicsPipeline*>(&Pipeline);
    if (!NriPipeline || NriPipeline->GetDevice() != Device || !NriPipeline->IsValid())
        return false;

    FNRIPipelineLayout* NewLayout = &NriPipeline->GetLayout();
    RootDescriptorStates.clear();
    BoundDescriptorSets.Empty();
    CurrentLayout = NewLayout;
    CurrentBindPoint = nri::BindPoint::GRAPHICS;
    Device->GetCore().CmdSetPipelineLayout(*Native, CurrentBindPoint, *CurrentLayout->GetNative());
    Device->GetCore().CmdSetPipeline(*Native, *NriPipeline->GetNative());
    return true;
}

bool FNRICommandList::SetComputePipeline(IRHIComputePipeline& Pipeline)
{
    if (!Device || !Native || !bRecording || bRenderPass)
        return false;
    auto* NriPipeline = dynamic_cast<FNRIComputePipeline*>(&Pipeline);
    if (!NriPipeline || NriPipeline->GetDevice() != Device || !NriPipeline->IsValid())
        return false;

    FNRIPipelineLayout* NewLayout = &NriPipeline->GetLayout();
    RootDescriptorStates.clear();
    BoundDescriptorSets.Empty();
    CurrentLayout = NewLayout;
    CurrentBindPoint = nri::BindPoint::COMPUTE;
    Device->GetCore().CmdSetPipelineLayout(*Native, CurrentBindPoint, *CurrentLayout->GetNative());
    Device->GetCore().CmdSetPipeline(*Native, *NriPipeline->GetNative());
    return true;
}

bool FNRICommandList::SetBindingSet(
    uint32_t RegisterSpace,
    IRHIBindingSet& BindingSet,
    const FRHIBindingOffset* DynamicOffsets,
    uint32_t DynamicOffsetCount)
{
    if (!Device || !Native || !bRecording || !CurrentLayout
        || (DynamicOffsetCount > 0 && !DynamicOffsets))
        return false;
    auto* NriSet = dynamic_cast<FNRIBindingSet*>(&BindingSet);
    if (!NriSet || !NriSet->IsValid())
        return false;

    FNRIResourceLayout* ResourceLayout = CurrentLayout->GetResourceLayout(RegisterSpace);
    if (!ResourceLayout || NriSet->GetDesc().Layout != ResourceLayout
        || ResourceLayout->GetDesc().RegisterSpace != RegisterSpace)
        return false;

    const TArray<FRHIResourceBindingDesc>& LayoutBindings = ResourceLayout->GetDesc().Bindings;
    const TArray<FRHIBindingResource>& Resources = NriSet->GetDesc().Resources;

    // Resolve the immutable binding-set resources and root descriptor indices
    // once per command-list/pipeline-layout pair. Per-draw calls then only update
    // dynamic offsets and the descriptor set when the active binding set changes.
    FNativeBindingSetCache* Cache = nullptr;
    for (FNativeBindingSetCache& Cached : NativeBindingSets)
        if (Cached.BindingSet == NriSet && Cached.PipelineLayout == CurrentLayout
            && Cached.RegisterSpace == RegisterSpace)
        {
            Cache = &Cached;
            break;
        }

    if (!Cache)
    {
        for (const FRHIBindingResource& Resource : Resources)
            if (Resource.RegisterSpace != RegisterSpace)
                return false;

        const auto FindLayoutBinding = [&LayoutBindings](uint32_t Binding) -> const FRHIResourceBindingDesc*
        {
            for (const FRHIResourceBindingDesc& Candidate : LayoutBindings)
                if (Candidate.Binding == Binding)
                    return &Candidate;
            return nullptr;
        };

        FNativeBindingSetCache NewCache;
        NewCache.BindingSet = NriSet;
        NewCache.PipelineLayout = CurrentLayout;
        NewCache.RegisterSpace = RegisterSpace;
        NewCache.bHasDescriptorRanges = CurrentLayout->HasDescriptorRanges(RegisterSpace);

        if (NewCache.bHasDescriptorRanges)
        {
            if (!CurrentLayout->GetNativeSetIndex(RegisterSpace, NewCache.NativeSetIndex)
                || !Device->AllocateDescriptorSet(
                    DescriptorPool, *CurrentLayout, NewCache.NativeSetIndex, NewCache.NativeSet)
                || !NewCache.NativeSet)
                return false;

            for (const FRHIBindingResource& Resource : Resources)
            {
                const FRHIResourceBindingDesc* Binding = FindLayoutBinding(Resource.Binding);
                if (!Binding || Binding->bDynamicOffset)
                    continue;

                const uint32_t RangeIndex =
                    CurrentLayout->FindRangeIndex(RegisterSpace, Resource.Binding);
                if (RangeIndex == std::numeric_limits<uint32_t>::max())
                    return false;

                nri::Descriptor* Descriptor = nullptr;
                switch (Binding->Type)
                {
                case ERHIResourceBindingType::ConstantBuffer:
                case ERHIResourceBindingType::StorageBuffer:
                {
                    auto* Buffer = dynamic_cast<FNRIBuffer*>(Resource.Buffer);
                    if (!Buffer || Buffer->GetDevice() != Device || !Buffer->IsValid()
                        || Resource.BufferOffset > Buffer->GetDesc().Size
                        || (Resource.BufferSize != 0
                            && Resource.BufferSize > Buffer->GetDesc().Size - Resource.BufferOffset))
                        return false;
                    nri::BufferViewDesc ViewDesc{};
                    ViewDesc.buffer = Buffer->GetNative();
                    ViewDesc.type = Binding->Type == ERHIResourceBindingType::ConstantBuffer
                        ? nri::BufferView::CONSTANT_BUFFER : ToNriBufferView(*Binding);
                    ViewDesc.offset = Resource.BufferOffset;
                    ViewDesc.size = Resource.BufferSize
                        ? Resource.BufferSize : Buffer->GetDesc().Size - Resource.BufferOffset;
                    if (Binding->Type == ERHIResourceBindingType::StorageBuffer)
                    {
                        if (Binding->BufferViewType == ERHIBufferViewType::Typed)
                        {
                            ViewDesc.format = ToNriBufferFormat(Binding->BufferFormat);
                            if (ViewDesc.format == nri::Format::UNKNOWN)
                                return false;
                        }
                        else if (Binding->BufferViewType == ERHIBufferViewType::Structured)
                        {
                            if (Binding->StructureStride == 0)
                                return false;
                            ViewDesc.structureStride = Binding->StructureStride;
                        }
                        else if (Binding->BufferViewType != ERHIBufferViewType::ByteAddress)
                        {
                            return false;
                        }
                    }
                    if (Device->GetCore().CreateBufferView(ViewDesc, Descriptor) != nri::Result::SUCCESS || !Descriptor)
                        return false;
                    OwnedBufferViews.push_back(Descriptor);
                    break;
                }
                case ERHIResourceBindingType::SampledTexture:
                case ERHIResourceBindingType::StorageTexture:
                {
                    auto* View = dynamic_cast<FNRITextureView*>(Resource.Texture);
                    if (!View || View->GetDevice() != Device || !View->IsValid())
                        return false;
                    Descriptor = Binding->Type == ERHIResourceBindingType::SampledTexture
                        ? View->GetSampledDescriptor() : View->GetStorageDescriptor();
                    if (!Descriptor)
                        return false;
                    break;
                }
                case ERHIResourceBindingType::Sampler:
                {
                    auto* Sampler = dynamic_cast<FNRISampler*>(Resource.Sampler);
                    if (!Sampler || Sampler->GetDevice() != Device || !Sampler->IsValid())
                        return false;
                    Descriptor = Sampler->GetNative();
                    break;
                }
                default:
                    return false;
                }

                nri::UpdateDescriptorRangeDesc Update{};
                Update.descriptorSet = NewCache.NativeSet;
                Update.rangeIndex = RangeIndex;
                Update.baseDescriptor = 0;
                Update.descriptors = &Descriptor;
                Update.descriptorNum = 1;
                // NRI's descriptor-update API does not expose a result status.
                Device->GetCore().UpdateDescriptorRanges(&Update, 1);
            }
        }

        for (const FRHIBindingResource& Resource : Resources)
        {
            const FRHIResourceBindingDesc* Binding = FindLayoutBinding(Resource.Binding);
            if (!Binding || !Binding->bDynamicOffset)
                continue;
            if (Binding->Type != ERHIResourceBindingType::ConstantBuffer)
                return false;

            auto* Buffer = dynamic_cast<FNRIBuffer*>(Resource.Buffer);
            if (!Buffer || Buffer->GetDevice() != Device || !Buffer->IsValid()
                || Resource.BufferOffset > Buffer->GetDesc().Size)
                return false;

            const uint64_t BufferRange = Resource.BufferSize
                ? Resource.BufferSize : Buffer->GetDesc().Size - Resource.BufferOffset;
            const uint32_t RootIndex =
                CurrentLayout->FindRootDescriptorIndex(RegisterSpace, Resource.Binding);
            if (RootIndex == std::numeric_limits<uint32_t>::max())
                return false;

            nri::Descriptor* Descriptor = nullptr;
            for (const FDynamicBufferViewCache& ExistingView : DynamicBufferViews)
            {
                if (ExistingView.Buffer == Buffer
                    && ExistingView.ResourceBufferOffset == Resource.BufferOffset
                    && ExistingView.BufferRange == BufferRange)
                {
                    Descriptor = ExistingView.Descriptor;
                    break;
                }
            }

            if (!Descriptor)
            {
                nri::BufferViewDesc ViewDesc{};
                ViewDesc.buffer = Buffer->GetNative();
                ViewDesc.type = nri::BufferView::CONSTANT_BUFFER;
                ViewDesc.offset = Resource.BufferOffset;
                ViewDesc.size = BufferRange;
                if (Device->GetCore().CreateBufferView(ViewDesc, Descriptor) != nri::Result::SUCCESS
                    || !Descriptor)
                {
                    return false;
                }

                OwnedBufferViews.push_back(Descriptor);
                FDynamicBufferViewCache& NewView = DynamicBufferViews.emplace_back();
                NewView.Buffer = Buffer;
                NewView.ResourceBufferOffset = Resource.BufferOffset;
                NewView.BufferRange = BufferRange;
                NewView.Descriptor = Descriptor;
            }

            FDynamicBindingCache& Dynamic = NewCache.DynamicBindings.emplace_back();
            Dynamic.Binding = Resource.Binding;
            Dynamic.Buffer = Buffer;
            Dynamic.ResourceBufferOffset = Resource.BufferOffset;
            Dynamic.BufferRange = BufferRange;
            Dynamic.RootIndex = RootIndex;
            Dynamic.Descriptor = Descriptor;
        }

        NativeBindingSets.push_back(eastl::move(NewCache));
        Cache = &NativeBindingSets.back();
    }

    if (Cache->bHasDescriptorRanges)
    {
        if (!Cache->NativeSet)
            return false;
        const FNRIBindingSet* const* LastBoundSet = BoundDescriptorSets.Find(RegisterSpace);
        if (!LastBoundSet || *LastBoundSet != NriSet)
        {
            nri::SetDescriptorSetDesc SetDesc{};
            SetDesc.setIndex = Cache->NativeSetIndex;
            SetDesc.descriptorSet = Cache->NativeSet;
            SetDesc.bindPoint = CurrentBindPoint;
            Device->GetCore().CmdSetDescriptorSet(*Native, SetDesc);
            BoundDescriptorSets.Add(RegisterSpace, NriSet);
        }
    }

    if (Cache->DynamicBindings.empty())
        return true;

    const uint32_t Alignment = Device->GetConstantBufferOffsetAlignment();
    for (FDynamicBindingCache& Dynamic : Cache->DynamicBindings)
    {
        FNRIBuffer* Buffer = Dynamic.Buffer;
        if (!Buffer || Buffer->GetDevice() != Device || !Buffer->IsValid()
            || Dynamic.ResourceBufferOffset > Buffer->GetDesc().Size)
            return false;

        uint64_t DynamicOffset = 0;
        bool bFoundDynamicOffset = false;
        for (uint32_t Index = 0; Index < DynamicOffsetCount; ++Index)
            if (DynamicOffsets[Index].RegisterSpace == RegisterSpace
                && DynamicOffsets[Index].Binding == Dynamic.Binding)
            {
                DynamicOffset = DynamicOffsets[Index].Offset;
                bFoundDynamicOffset = true;
                break;
            }
        if (!bFoundDynamicOffset)
            return false;

        const uint64_t BufferSize = Buffer->GetDesc().Size;
        if (DynamicOffset > BufferSize - Dynamic.ResourceBufferOffset
            || Dynamic.BufferRange > BufferSize - Dynamic.ResourceBufferOffset - DynamicOffset)
            return false;

        const uint64_t EffectiveOffset = Dynamic.ResourceBufferOffset + DynamicOffset;
        if (EffectiveOffset % Alignment != 0
            || EffectiveOffset > std::numeric_limits<uint32_t>::max())
            return false;

        const uint32_t RootOffset = static_cast<uint32_t>(DynamicOffset);
        FDynamicRootDescriptorState* RootState = nullptr;
        for (FDynamicRootDescriptorState& ExistingState : RootDescriptorStates)
        {
            if (ExistingState.PipelineLayout == CurrentLayout
                && ExistingState.BindPoint == CurrentBindPoint
                && ExistingState.RootIndex == Dynamic.RootIndex)
            {
                RootState = &ExistingState;
                break;
            }
        }
        if (!RootState)
            RootState = &RootDescriptorStates.emplace_back();

        if (RootState->Descriptor != Dynamic.Descriptor
            || RootState->Offset != RootOffset
            || RootState->PipelineLayout != CurrentLayout
            || RootState->BindPoint != CurrentBindPoint)
        {
            nri::SetRootDescriptorDesc RootDesc{};
            RootDesc.rootDescriptorIndex = Dynamic.RootIndex;
            RootDesc.descriptor = Dynamic.Descriptor;
            RootDesc.offset = RootOffset;
            RootDesc.bindPoint = CurrentBindPoint;
            Device->GetCore().CmdSetRootDescriptor(*Native, RootDesc);

            RootState->PipelineLayout = CurrentLayout;
            RootState->BindPoint = CurrentBindPoint;
            RootState->RootIndex = Dynamic.RootIndex;
            RootState->Descriptor = Dynamic.Descriptor;
            RootState->Offset = RootOffset;
        }
    }

    return true;
}

bool FNRICommandList::SetVertexBuffers(uint32_t FirstSlot, const FRHIBufferView* Buffers, uint32_t BufferCount)
{
    if (!Device || !Native || !bRecording || !Buffers || BufferCount == 0)
        return false;
    std::vector<nri::VertexBufferDesc> NativeBuffers(BufferCount);
    for (uint32_t Index = 0; Index < BufferCount; ++Index)
    {
        auto* Buffer = dynamic_cast<FNRIBuffer*>(Buffers[Index].Buffer);
        if (!Buffer || Buffer->GetDevice() != Device || !Buffers[Index].IsValid()
            || Buffers[Index].Stride == 0)
            return false;
        NativeBuffers[Index].buffer = Buffer->GetNative();
        NativeBuffers[Index].offset = Buffers[Index].Offset;
        NativeBuffers[Index].stride = Buffers[Index].Stride;
    }
    Device->GetCore().CmdSetVertexBuffers(*Native, FirstSlot, NativeBuffers.data(), BufferCount);
    return true;
}

bool FNRICommandList::SetIndexBuffer(const FRHIBufferView& BufferView, ERHIIndexFormat Format)
{
    if (!Device || !Native || !bRecording || !BufferView.IsValid())
        return false;
    auto* Buffer = dynamic_cast<FNRIBuffer*>(BufferView.Buffer);
    const uint64_t IndexSize = Format == ERHIIndexFormat::UInt32 ? 4 : 2;
    if (!Buffer || Buffer->GetDevice() != Device || BufferView.Offset % IndexSize != 0
        || BufferView.Size < IndexSize || BufferView.Size % IndexSize != 0)
        return false;
    Device->GetCore().CmdSetIndexBuffer(*Native, *Buffer->GetNative(), BufferView.Offset,
        Format == ERHIIndexFormat::UInt32 ? nri::IndexType::UINT32 : nri::IndexType::UINT16);
    return true;
}

bool FNRICommandList::SetViewport(const FRHIViewport& Viewport)
{
    if (!Device || !Native || !bRecording)
        return false;
    nri::Viewport NativeViewport{};
    NativeViewport.x = Viewport.X;
    NativeViewport.y = Viewport.Y;
    NativeViewport.width = Viewport.Width;
    NativeViewport.height = Viewport.Height;
    NativeViewport.depthMin = Viewport.MinDepth;
    NativeViewport.depthMax = Viewport.MaxDepth;
    NativeViewport.originBottomLeft = false;
    Device->GetCore().CmdSetViewports(*Native, &NativeViewport, 1);
    return true;
}

bool FNRICommandList::SetScissor(const FRHIRect& Scissor)
{
    if (!Device || !Native || !bRecording || Scissor.IsEmpty())
        return false;
    if (Scissor.X < std::numeric_limits<int16_t>::min() || Scissor.X > std::numeric_limits<int16_t>::max()
        || Scissor.Y < std::numeric_limits<int16_t>::min() || Scissor.Y > std::numeric_limits<int16_t>::max())
        return false;
    nri::Rect NativeRect{};
    NativeRect.x = static_cast<int16_t>(Scissor.X);
    NativeRect.y = static_cast<int16_t>(Scissor.Y);
    NativeRect.width = static_cast<nri::Dim_t>(Scissor.Width);
    NativeRect.height = static_cast<nri::Dim_t>(Scissor.Height);
    Device->GetCore().CmdSetScissors(*Native, &NativeRect, 1);
    return true;
}

bool FNRICommandList::Draw(uint32_t VertexCount, uint32_t InstanceCount,
    uint32_t FirstVertex, uint32_t FirstInstance)
{
    if (!Device || !Native || !bRecording || !bRenderPass || VertexCount == 0 || InstanceCount == 0)
        return false;
    nri::DrawDesc Desc{};
    Desc.vertexNum = VertexCount;
    Desc.instanceNum = InstanceCount;
    Desc.baseVertex = FirstVertex;
    Desc.baseInstance = FirstInstance;
    Device->GetCore().CmdDraw(*Native, Desc);
    return true;
}

bool FNRICommandList::DrawIndexed(uint32_t IndexCount, uint32_t InstanceCount,
    uint32_t FirstIndex, int32_t VertexOffset, uint32_t FirstInstance)
{
    if (!Device || !Native || !bRecording || !bRenderPass || IndexCount == 0 || InstanceCount == 0)
        return false;
    nri::DrawIndexedDesc Desc{};
    Desc.indexNum = IndexCount;
    Desc.instanceNum = InstanceCount;
    Desc.baseIndex = FirstIndex;
    Desc.baseVertex = VertexOffset;
    Desc.baseInstance = FirstInstance;
    Device->GetCore().CmdDrawIndexed(*Native, Desc);
    return true;
}

bool FNRICommandList::Dispatch(uint32_t GroupCountX, uint32_t GroupCountY, uint32_t GroupCountZ)
{
    if (!Device || !Native || !bRecording || bRenderPass || GroupCountX == 0 || GroupCountY == 0 || GroupCountZ == 0)
        return false;
    nri::DispatchDesc Desc{};
    Desc.workGroupNumX = GroupCountX;
    Desc.workGroupNumY = GroupCountY;
    Desc.workGroupNumZ = GroupCountZ;
    Device->GetCore().CmdDispatch(*Native, Desc);
    return true;
}

bool FNRICommandList::ResourceBarrier(const FRHIResourceBarrierDesc* Barriers, uint32_t BarrierCount)
{
    if (!Device || !Native || !bRecording || bRenderPass || !Barriers || BarrierCount == 0)
        return false;

    std::vector<nri::BufferBarrierDesc> BufferBarriers;
    std::vector<nri::TextureBarrierDesc> TextureBarriers;
    std::vector<FPendingTextureState> StateUpdates;
    for (uint32_t Index = 0; Index < BarrierCount; ++Index)
    {
        const FRHIResourceBarrierDesc& Barrier = Barriers[Index];
        if (!Barrier.Resource)
            return false;

        if (auto* TextureView = dynamic_cast<FNRITextureView*>(Barrier.Resource))
        {
            if (TextureView->GetDevice() != Device || !TextureView->IsValid())
                return false;

            FNRITexture& Texture = TextureView->GetTexture();
            const FRHITextureViewDesc& ViewDesc = TextureView->GetDesc();
            const FRHITextureDesc& TextureDesc = Texture.GetDesc();
            nri::TextureBarrierDesc NativeBarrier{};
            NativeBarrier.texture = Texture.GetNative();
            const nri::AccessStage Before = ToNriAccessStage(Barrier.Before, GetQueueType());
            const nri::AccessStage After = ToNriAccessStage(Barrier.After, GetQueueType());
            NativeBarrier.before.access = Before.access;
            NativeBarrier.before.stages = Before.stages;
            NativeBarrier.before.layout = ToNriLayout(Barrier.Before, GetQueueType());
            NativeBarrier.after.access = After.access;
            NativeBarrier.after.stages = After.stages;
            NativeBarrier.after.layout = ToNriLayout(Barrier.After, GetQueueType());

            if (Barrier.Subresource == 0xFFFFFFFFu)
            {
                NativeBarrier.mipOffset = static_cast<nri::Dim_t>(ViewDesc.BaseMipLevel);
                NativeBarrier.mipNum = static_cast<nri::Dim_t>(ViewDesc.MipLevelCount);
                NativeBarrier.layerOffset = static_cast<nri::Dim_t>(ViewDesc.BaseArrayLayer);
                NativeBarrier.layerNum = static_cast<nri::Dim_t>(ViewDesc.ArrayLayerCount);

                for (uint32_t Layer = ViewDesc.BaseArrayLayer;
                    Layer < ViewDesc.BaseArrayLayer + ViewDesc.ArrayLayerCount; ++Layer)
                {
                    for (uint32_t Mip = ViewDesc.BaseMipLevel;
                        Mip < ViewDesc.BaseMipLevel + ViewDesc.MipLevelCount; ++Mip)
                    {
                        StateUpdates.push_back({
                            &Texture, Layer * TextureDesc.NumMips + Mip, Barrier.After
                        });
                    }
                }
            }
            else
            {
                const uint64_t Layer = Barrier.Subresource / TextureDesc.NumMips;
                const uint64_t Mip = Barrier.Subresource % TextureDesc.NumMips;
                if (Mip < ViewDesc.BaseMipLevel || Mip >= ViewDesc.BaseMipLevel + ViewDesc.MipLevelCount
                    || Layer < ViewDesc.BaseArrayLayer || Layer >= ViewDesc.BaseArrayLayer + ViewDesc.ArrayLayerCount)
                    return false;
                NativeBarrier.mipOffset = static_cast<nri::Dim_t>(Mip);
                NativeBarrier.mipNum = 1;
                NativeBarrier.layerOffset = static_cast<nri::Dim_t>(Layer);
                NativeBarrier.layerNum = 1;
                StateUpdates.push_back({
                    &Texture, static_cast<uint32_t>(Layer * TextureDesc.NumMips + Mip), Barrier.After
                });
            }
            NativeBarrier.planes = nri::PlaneBits::ALL;
            TextureBarriers.push_back(NativeBarrier);
        }
        else if (auto* Texture = dynamic_cast<FNRITexture*>(Barrier.Resource))
        {
            if (Texture->GetDevice() != Device || !Texture->IsValid())
                return false;
            const FRHITextureDesc& TextureDesc = Texture->GetDesc();
            nri::TextureBarrierDesc NativeBarrier{};
            NativeBarrier.texture = Texture->GetNative();
            const nri::AccessStage Before = ToNriAccessStage(Barrier.Before, GetQueueType());
            const nri::AccessStage After = ToNriAccessStage(Barrier.After, GetQueueType());
            NativeBarrier.before.access = Before.access;
            NativeBarrier.before.stages = Before.stages;
            NativeBarrier.before.layout = ToNriLayout(Barrier.Before, GetQueueType());
            NativeBarrier.after.access = After.access;
            NativeBarrier.after.stages = After.stages;
            NativeBarrier.after.layout = ToNriLayout(Barrier.After, GetQueueType());

            if (Barrier.Subresource == 0xFFFFFFFFu)
            {
                NativeBarrier.mipOffset = 0;
                NativeBarrier.mipNum = nri::REMAINING;
                NativeBarrier.layerOffset = 0;
                NativeBarrier.layerNum = nri::REMAINING;
                for (uint32_t Subresource = 0;
                    Subresource < Texture->GetSubresourceCount(); ++Subresource)
                {
                    StateUpdates.push_back({Texture, Subresource, Barrier.After});
                }
            }
            else
            {
                const uint64_t Layer = Barrier.Subresource / TextureDesc.NumMips;
                const uint64_t Mip = Barrier.Subresource % TextureDesc.NumMips;
                if (Layer >= TextureDesc.ArrayLayers || Mip >= TextureDesc.NumMips)
                    return false;
                NativeBarrier.mipOffset = static_cast<nri::Dim_t>(Mip);
                NativeBarrier.mipNum = 1;
                NativeBarrier.layerOffset = static_cast<nri::Dim_t>(Layer);
                NativeBarrier.layerNum = 1;
                StateUpdates.push_back({Texture, Barrier.Subresource, Barrier.After});
            }
            NativeBarrier.planes = nri::PlaneBits::ALL;
            TextureBarriers.push_back(NativeBarrier);
        }
        else if (auto* Buffer = dynamic_cast<FNRIBuffer*>(Barrier.Resource))
        {
            if (Buffer->GetDevice() != Device || !Buffer->IsValid())
                return false;
            nri::BufferBarrierDesc NativeBarrier{};
            NativeBarrier.buffer = Buffer->GetNative();
            NativeBarrier.before = ToNriAccessStage(Barrier.Before, GetQueueType());
            NativeBarrier.after = ToNriAccessStage(Barrier.After, GetQueueType());
            BufferBarriers.push_back(NativeBarrier);
        }
        else
        {
            return false;
        }
    }

    nri::BarrierDesc NativeDesc{};
    NativeDesc.buffers = BufferBarriers.empty() ? nullptr : BufferBarriers.data();
    NativeDesc.bufferNum = static_cast<uint32_t>(BufferBarriers.size());
    NativeDesc.textures = TextureBarriers.empty() ? nullptr : TextureBarriers.data();
    NativeDesc.textureNum = static_cast<uint32_t>(TextureBarriers.size());
    Device->GetCore().CmdBarrier(*Native, NativeDesc);
    PendingTextureStates.insert(
        PendingTextureStates.end(), StateUpdates.begin(), StateUpdates.end());
    return true;
}

bool FNRICommandList::DrawIndirect(IRHIBuffer& Arguments, uint64_t Offset, uint32_t DrawCount, uint32_t Stride)
{
    if (!Device || !Native || !bRecording || !bRenderPass || DrawCount == 0)
        return false;
    auto* Buffer = dynamic_cast<FNRIBuffer*>(&Arguments);
    const uint64_t Required = DrawCount == 0 ? 0 : (static_cast<uint64_t>(DrawCount) - 1) * Stride + 16;
    if (!Buffer || Buffer->GetDevice() != Device || !Buffer->IsValid() || Stride < 16
        || Offset > Buffer->GetDesc().Size || Required > Buffer->GetDesc().Size - Offset)
        return false;
    Device->GetCore().CmdDrawIndirect(*Native, *Buffer->GetNative(), Offset, DrawCount, Stride, nullptr, 0);
    return true;
}

bool FNRICommandList::DrawIndexedIndirect(IRHIBuffer& Arguments, uint64_t Offset, uint32_t DrawCount, uint32_t Stride)
{
    if (!Device || !Native || !bRecording || !bRenderPass || DrawCount == 0)
        return false;
    auto* Buffer = dynamic_cast<FNRIBuffer*>(&Arguments);
    const uint64_t Required = DrawCount == 0 ? 0 : (static_cast<uint64_t>(DrawCount) - 1) * Stride + 20;
    if (!Buffer || Buffer->GetDevice() != Device || !Buffer->IsValid() || Stride < 20
        || Offset > Buffer->GetDesc().Size || Required > Buffer->GetDesc().Size - Offset)
        return false;
    Device->GetCore().CmdDrawIndexedIndirect(*Native, *Buffer->GetNative(), Offset, DrawCount, Stride, nullptr, 0);
    return true;
}

bool FNRICommandList::DispatchIndirect(IRHIBuffer& Arguments, uint64_t Offset)
{
    if (!Device || !Native || !bRecording || bRenderPass)
        return false;
    auto* Buffer = dynamic_cast<FNRIBuffer*>(&Arguments);
    if (!Buffer || Buffer->GetDevice() != Device || !Buffer->IsValid()
        || Offset > Buffer->GetDesc().Size || sizeof(uint32_t) * 3 > Buffer->GetDesc().Size - Offset)
        return false;
    Device->GetCore().CmdDispatchIndirect(*Native, *Buffer->GetNative(), Offset);
    return true;
}

bool FNRICommandList::CopyBuffer(IRHIBuffer& Destination, uint64_t DestinationOffset,
    IRHIBuffer& Source, uint64_t SourceOffset, uint64_t Size)
{
    if (!Device || !Native || !bRecording || bRenderPass || Size == 0)
        return false;
    auto* Dst = dynamic_cast<FNRIBuffer*>(&Destination);
    auto* Src = dynamic_cast<FNRIBuffer*>(&Source);
    if (!Dst || !Src || Dst->GetDevice() != Device || Src->GetDevice() != Device
        || !Dst->IsValid() || !Src->IsValid()
        || DestinationOffset > Dst->GetDesc().Size || Size > Dst->GetDesc().Size - DestinationOffset
        || SourceOffset > Src->GetDesc().Size || Size > Src->GetDesc().Size - SourceOffset)
        return false;
    Device->GetCore().CmdCopyBuffer(*Native, *Dst->GetNative(), DestinationOffset,
        *Src->GetNative(), SourceOffset, Size);
    return true;
}

bool FNRICommandList::CopyTexture(IRHITextureView& Destination, const FRHITextureRegion& DestinationRegion,
    IRHITextureView& Source, const FRHITextureRegion& SourceRegion)
{
    if (!Device || !Native || !bRecording || bRenderPass
        || !DestinationRegion.IsValid() || !SourceRegion.IsValid())
        return false;
    auto* Dst = dynamic_cast<FNRITextureView*>(&Destination);
    auto* Src = dynamic_cast<FNRITextureView*>(&Source);
    if (!Dst || !Src || Dst->GetDevice() != Device || Src->GetDevice() != Device
        || !Dst->IsValid() || !Src->IsValid())
        return false;

    const auto RegionFits = [](const FNRITextureView& View, const FRHITextureRegion& Region)
    {
        const FRHITextureViewDesc& ViewDesc = View.GetDesc();
        const FRHITextureDesc& TextureDesc = View.GetTexture().GetDesc();
        if (Region.MipLevel < ViewDesc.BaseMipLevel
            || Region.MipLevel >= ViewDesc.BaseMipLevel + ViewDesc.MipLevelCount
            || Region.ArrayLayer < ViewDesc.BaseArrayLayer
            || Region.ArrayLayer >= ViewDesc.BaseArrayLayer + ViewDesc.ArrayLayerCount)
            return false;
        const uint32_t Shift = std::min(Region.MipLevel, 31u);
        const uint32_t Width = std::max(1u, TextureDesc.Width >> Shift);
        const uint32_t Height = std::max(1u, TextureDesc.Height >> Shift);
        const uint32_t Depth = TextureDesc.Dimension == ERHITextureDimension::Texture3D
            ? std::max(1u, TextureDesc.Depth >> Shift) : TextureDesc.Depth;
        return Region.X <= Width && Region.Width <= Width - Region.X
            && Region.Y <= Height && Region.Height <= Height - Region.Y
            && Region.Z <= Depth && Region.Depth <= Depth - Region.Z;
    };
    if (!RegionFits(*Dst, DestinationRegion) || !RegionFits(*Src, SourceRegion)
        || Dst->GetTexture().GetDesc().Format != Src->GetTexture().GetDesc().Format)
        return false;

    nri::TextureRegionDesc DstRegion{};
    DstRegion.x = static_cast<nri::Dim_t>(DestinationRegion.X);
    DstRegion.y = static_cast<nri::Dim_t>(DestinationRegion.Y);
    DstRegion.z = static_cast<nri::Dim_t>(DestinationRegion.Z);
    DstRegion.width = static_cast<nri::Dim_t>(DestinationRegion.Width);
    DstRegion.height = static_cast<nri::Dim_t>(DestinationRegion.Height);
    DstRegion.depth = static_cast<nri::Dim_t>(DestinationRegion.Depth);
    DstRegion.mipOffset = static_cast<nri::Dim_t>(DestinationRegion.MipLevel);
    DstRegion.layerOffset = static_cast<nri::Dim_t>(DestinationRegion.ArrayLayer);
    DstRegion.planes = nri::PlaneBits::ALL;

    nri::TextureRegionDesc SrcRegion{};
    SrcRegion.x = static_cast<nri::Dim_t>(SourceRegion.X);
    SrcRegion.y = static_cast<nri::Dim_t>(SourceRegion.Y);
    SrcRegion.z = static_cast<nri::Dim_t>(SourceRegion.Z);
    SrcRegion.width = static_cast<nri::Dim_t>(SourceRegion.Width);
    SrcRegion.height = static_cast<nri::Dim_t>(SourceRegion.Height);
    SrcRegion.depth = static_cast<nri::Dim_t>(SourceRegion.Depth);
    SrcRegion.mipOffset = static_cast<nri::Dim_t>(SourceRegion.MipLevel);
    SrcRegion.layerOffset = static_cast<nri::Dim_t>(SourceRegion.ArrayLayer);
    SrcRegion.planes = nri::PlaneBits::ALL;

    Device->GetCore().CmdCopyTexture(*Native, *Dst->GetTexture().GetNative(), &DstRegion,
        *Src->GetTexture().GetNative(), &SrcRegion);
    return true;
}

bool FNRICommandList::CopyBufferToTexture(IRHITexture& Destination,
    const FRHITextureRegion& DestinationRegion, IRHIBuffer& Source,
    const FRHITextureDataLayout& SourceLayout)
{
    auto* Dst = dynamic_cast<FNRITexture*>(&Destination);
    auto* Src = dynamic_cast<FNRIBuffer*>(&Source);
    if (!Device || !Native || !bRecording || bRenderPass || !Dst || !Src
        || Dst->GetDevice() != Device || Src->GetDevice() != Device
        || !Dst->IsValid() || !Src->IsValid() || !DestinationRegion.IsValid()
        || Dst->GetDesc().SampleCount != 1
        || !RHIHasFlag(Dst->GetDesc().UsageFlags, ERHITextureUsageFlags::TransferDestination)
        || !RHIHasFlag(Src->GetDesc().Usage, ERHIBufferUsageFlags::TransferSource)
        || DestinationRegion.MipLevel >= Dst->GetDesc().NumMips
        || DestinationRegion.ArrayLayer >= Dst->GetDesc().ArrayLayers)
        return false;

    const uint32_t BytesPerPixel = GetFormatBytesPerPixel(Dst->GetDesc().Format);
    const uint32_t RowAlignment = std::max(1u, Device->GetCapabilities().TextureTransferRowPitchAlignment);
    const uint32_t SliceAlignment = std::max(1u, Device->GetCapabilities().TextureTransferSlicePitchAlignment);
    const uint64_t MinRow = static_cast<uint64_t>(DestinationRegion.Width) * BytesPerPixel;
    uint64_t Required = 0;
    const FRHITextureDesc& TextureDesc = Dst->GetDesc();
    const uint32_t Shift = std::min(DestinationRegion.MipLevel, 31u);
    const uint32_t Width = std::max(1u, TextureDesc.Width >> Shift);
    const uint32_t Height = std::max(1u, TextureDesc.Height >> Shift);
    const uint32_t Depth = TextureDesc.Dimension == ERHITextureDimension::Texture3D
        ? std::max(1u, TextureDesc.Depth >> Shift) : 1u;
    if (BytesPerPixel == 0 || MinRow > UINT32_MAX
        || !ComputeTextureBufferRangeEnd(SourceLayout, DestinationRegion.Height,
            DestinationRegion.Depth, MinRow, Required)
        || SourceLayout.RowPitch % RowAlignment != 0
        || SourceLayout.SlicePitch % SliceAlignment != 0 || SourceLayout.BufferOffset % SliceAlignment != 0
        || Required > Src->GetDesc().Size
        || DestinationRegion.X > Width || DestinationRegion.Width > Width - DestinationRegion.X
        || DestinationRegion.Y > Height || DestinationRegion.Height > Height - DestinationRegion.Y
        || DestinationRegion.Z > Depth || DestinationRegion.Depth > Depth - DestinationRegion.Z
        || (TextureDesc.Dimension != ERHITextureDimension::Texture3D
            && (DestinationRegion.Z != 0 || DestinationRegion.Depth != 1)))
        return false;

    nri::TextureRegionDesc Region{};
    Region.x = DestinationRegion.X; Region.y = DestinationRegion.Y; Region.z = DestinationRegion.Z;
    Region.width = DestinationRegion.Width; Region.height = DestinationRegion.Height; Region.depth = DestinationRegion.Depth;
    Region.mipOffset = DestinationRegion.MipLevel; Region.layerOffset = DestinationRegion.ArrayLayer;
    Region.planes = nri::PlaneBits::ALL;
    nri::TextureDataLayoutDesc Layout{};
    Layout.offset = SourceLayout.BufferOffset;
    Layout.rowPitch = SourceLayout.RowPitch;
    Layout.slicePitch = SourceLayout.SlicePitch;
    Device->GetCore().CmdUploadBufferToTexture(*Native, *Dst->GetNative(), Region, *Src->GetNative(), Layout);
    return true;
}

bool FNRICommandList::CopyTextureToBuffer(IRHIBuffer& Destination,
    const FRHITextureDataLayout& DestinationLayout, IRHITexture& Source,
    const FRHITextureRegion& SourceRegion)
{
    auto* Dst = dynamic_cast<FNRIBuffer*>(&Destination);
    auto* Src = dynamic_cast<FNRITexture*>(&Source);
    if (!Device || !Native || !bRecording || bRenderPass || !Dst || !Src
        || Dst->GetDevice() != Device || Src->GetDevice() != Device
        || !Dst->IsValid() || !Src->IsValid() || !SourceRegion.IsValid()
        || Src->GetDesc().SampleCount != 1
        || !RHIHasFlag(Src->GetDesc().UsageFlags, ERHITextureUsageFlags::TransferSource)
        || !RHIHasFlag(Dst->GetDesc().Usage, ERHIBufferUsageFlags::TransferDestination)
        || SourceRegion.MipLevel >= Src->GetDesc().NumMips
        || SourceRegion.ArrayLayer >= Src->GetDesc().ArrayLayers)
        return false;

    const uint32_t BytesPerPixel = GetFormatBytesPerPixel(Src->GetDesc().Format);
    const uint32_t RowAlignment = std::max(1u, Device->GetCapabilities().TextureTransferRowPitchAlignment);
    const uint32_t SliceAlignment = std::max(1u, Device->GetCapabilities().TextureTransferSlicePitchAlignment);
    const uint64_t MinRow = static_cast<uint64_t>(SourceRegion.Width) * BytesPerPixel;
    uint64_t Required = 0;
    const FRHITextureDesc& TextureDesc = Src->GetDesc();
    const uint32_t Shift = std::min(SourceRegion.MipLevel, 31u);
    const uint32_t Width = std::max(1u, TextureDesc.Width >> Shift);
    const uint32_t Height = std::max(1u, TextureDesc.Height >> Shift);
    const uint32_t Depth = TextureDesc.Dimension == ERHITextureDimension::Texture3D
        ? std::max(1u, TextureDesc.Depth >> Shift) : 1u;
    if (BytesPerPixel == 0 || MinRow > UINT32_MAX
        || !ComputeTextureBufferRangeEnd(DestinationLayout, SourceRegion.Height,
            SourceRegion.Depth, MinRow, Required)
        || DestinationLayout.RowPitch % RowAlignment != 0
        || DestinationLayout.SlicePitch % SliceAlignment != 0 || DestinationLayout.BufferOffset % SliceAlignment != 0
        || Required > Dst->GetDesc().Size
        || SourceRegion.X > Width || SourceRegion.Width > Width - SourceRegion.X
        || SourceRegion.Y > Height || SourceRegion.Height > Height - SourceRegion.Y
        || SourceRegion.Z > Depth || SourceRegion.Depth > Depth - SourceRegion.Z
        || (TextureDesc.Dimension != ERHITextureDimension::Texture3D
            && (SourceRegion.Z != 0 || SourceRegion.Depth != 1)))
        return false;

    nri::TextureRegionDesc Region{};
    Region.x = SourceRegion.X; Region.y = SourceRegion.Y; Region.z = SourceRegion.Z;
    Region.width = SourceRegion.Width; Region.height = SourceRegion.Height; Region.depth = SourceRegion.Depth;
    Region.mipOffset = SourceRegion.MipLevel; Region.layerOffset = SourceRegion.ArrayLayer;
    Region.planes = nri::PlaneBits::ALL;
    nri::TextureDataLayoutDesc Layout{};
    Layout.offset = DestinationLayout.BufferOffset;
    Layout.rowPitch = DestinationLayout.RowPitch;
    Layout.slicePitch = DestinationLayout.SlicePitch;
    Device->GetCore().CmdReadbackTextureToBuffer(*Native, *Dst->GetNative(), Layout, *Src->GetNative(), Region);
    return true;
}

bool FNRICommandList::ResolveTexture(IRHITexture& Destination,
    const FRHITextureRegion& DestinationRegion, IRHITexture& Source,
    const FRHITextureRegion& SourceRegion, ERHIResolveMode Mode)
{
    auto* Dst = dynamic_cast<FNRITexture*>(&Destination);
    auto* Src = dynamic_cast<FNRITexture*>(&Source);
    if (!Device || !Native || !bRecording || bRenderPass || !Dst || !Src
        || Dst->GetDevice() != Device || Src->GetDevice() != Device
        || !Dst->IsValid() || !Src->IsValid() || !DestinationRegion.IsValid() || !SourceRegion.IsValid()
        || Dst->GetDesc().SampleCount != 1 || Src->GetDesc().SampleCount <= 1
        || Dst->GetDesc().Format != Src->GetDesc().Format
        || !RHIHasFlag(Dst->GetDesc().UsageFlags, ERHITextureUsageFlags::TransferDestination)
        || !RHIHasFlag(Src->GetDesc().UsageFlags, ERHITextureUsageFlags::TransferSource)
        || Dst->GetDesc().Dimension != Src->GetDesc().Dimension
        || DestinationRegion.Width != SourceRegion.Width || DestinationRegion.Height != SourceRegion.Height
        || DestinationRegion.Depth != SourceRegion.Depth)
        return false;

    nri::ResolveOp NativeMode = nri::ResolveOp::AVERAGE;
    switch (Mode)
    {
    case ERHIResolveMode::Average: NativeMode = nri::ResolveOp::AVERAGE; break;
    case ERHIResolveMode::Minimum: NativeMode = nri::ResolveOp::MIN; break;
    case ERHIResolveMode::Maximum: NativeMode = nri::ResolveOp::MAX; break;
    case ERHIResolveMode::SampleZero: NativeMode = nri::ResolveOp::SAMPLE_ZERO; break;
    default: return false;
    }
    const uint32_t ResolveBit = 1u << static_cast<uint32_t>(Mode);
    if ((Device->GetFormatCapabilities(Dst->GetDesc().Format).SupportedResolveModes & ResolveBit) == 0)
        return false;
    const auto RegionFits = [](const FNRITexture& Texture, const FRHITextureRegion& Region)
    {
        const FRHITextureDesc& Desc = Texture.GetDesc();
        if (Region.MipLevel >= Desc.NumMips || Region.ArrayLayer >= Desc.ArrayLayers)
            return false;
        const uint32_t Shift = std::min(Region.MipLevel, 31u);
        const uint32_t Width = std::max(1u, Desc.Width >> Shift);
        const uint32_t Height = std::max(1u, Desc.Height >> Shift);
        const uint32_t Depth = Desc.Dimension == ERHITextureDimension::Texture3D
            ? std::max(1u, Desc.Depth >> Shift) : 1u;
        return Region.X <= Width && Region.Width <= Width - Region.X
            && Region.Y <= Height && Region.Height <= Height - Region.Y
            && Region.Z <= Depth && Region.Depth <= Depth - Region.Z
            && (Desc.Dimension == ERHITextureDimension::Texture3D || (Region.Z == 0 && Region.Depth == 1));
    };
    if (!RegionFits(*Dst, DestinationRegion) || !RegionFits(*Src, SourceRegion))
        return false;
    const auto MakeRegion = [](const FRHITextureRegion& In)
    {
        nri::TextureRegionDesc Out{};
        Out.x = In.X; Out.y = In.Y; Out.z = In.Z;
        Out.width = In.Width; Out.height = In.Height; Out.depth = In.Depth;
        Out.mipOffset = In.MipLevel; Out.layerOffset = In.ArrayLayer;
        Out.planes = nri::PlaneBits::ALL;
        return Out;
    };
    const nri::TextureRegionDesc NativeDestination = MakeRegion(DestinationRegion);
    const nri::TextureRegionDesc NativeSource = MakeRegion(SourceRegion);
    Device->GetCore().CmdResolveTexture(*Native, *Dst->GetNative(), &NativeDestination,
        *Src->GetNative(), &NativeSource, NativeMode);
    return true;
}

void FNRICommandList::SetBlendConstants(const FRHIColor& Constants)
{
    if (!Device || !Native || !bRecording)
        return;
    nri::Color32f Color{ Constants.R, Constants.G, Constants.B, Constants.A };
    Device->GetCore().CmdSetBlendConstants(*Native, Color);
}

void FNRICommandList::SetStencilReference(uint8_t FrontReference, uint8_t BackReference)
{
    if (Device && Native && bRecording)
        Device->GetCore().CmdSetStencilReference(*Native, FrontReference, BackReference);
}

void FNRICommandList::PushDebugGroup(const char* Name)
{
    if (Device && Native && bRecording)
        Device->GetCore().CmdBeginAnnotation(*Native, Name ? Name : "Telos", NriBgra(80, 120, 200));
}

void FNRICommandList::PopDebugGroup()
{
    if (Device && Native && bRecording)
        Device->GetCore().CmdEndAnnotation(*Native);
}

bool FNRIDevice::SelectAdapter(const FRHIDeviceDesc& Desc, nri::GraphicsAPI API, nri::AdapterDesc& OutAdapter)
{
    uint32_t AdapterCount = 0;
    nri::Result Result = nri::nriEnumerateAdapters(nullptr, AdapterCount, API);
    if (Result != nri::Result::SUCCESS || AdapterCount == 0)
        return false;

    std::vector<nri::AdapterDesc> Adapters(AdapterCount);
    Result = nri::nriEnumerateAdapters(Adapters.data(), AdapterCount, API);
    if (Result != nri::Result::SUCCESS)
        return false;

    // A non-zero AdapterIndex is an explicit caller choice. Index zero remains
    // the automatic/default choice when high-performance selection is enabled.
    if (Desc.AdapterIndex != 0 || !Desc.bPreferHighPerformance)
    {
        if (Desc.AdapterIndex >= AdapterCount)
            return false;
        OutAdapter = Adapters[Desc.AdapterIndex];
        return (static_cast<uint32_t>(OutAdapter.supportedGraphicsAPIs)
            & static_cast<uint32_t>(API)) != 0;
    }

    const auto GetArchitectureRank = [](nri::Architecture Architecture) -> uint32_t
    {
        switch (Architecture)
        {
        case nri::Architecture::DISCRETE: return 4;
        case nri::Architecture::INTEGRATED: return 3;
        case nri::Architecture::UNKNOWN: return 2;
        case nri::Architecture::VIRTUAL: return 1;
        case nri::Architecture::SOFTWARE: return 0;
        default: return 0;
        }
    };

    const nri::AdapterDesc* BestAdapter = nullptr;
    uint32_t BestArchitectureRank = 0;
    for (const nri::AdapterDesc& Adapter : Adapters)
    {
        if ((static_cast<uint32_t>(Adapter.supportedGraphicsAPIs)
                & static_cast<uint32_t>(API)) == 0)
        {
            continue;
        }

        const uint32_t ArchitectureRank = GetArchitectureRank(Adapter.architecture);
        if (!BestAdapter
            || ArchitectureRank > BestArchitectureRank
            || (ArchitectureRank == BestArchitectureRank
                && Adapter.videoMemorySize > BestAdapter->videoMemorySize)
            || (ArchitectureRank == BestArchitectureRank
                && Adapter.videoMemorySize == BestAdapter->videoMemorySize
                && Adapter.sharedSystemMemorySize > BestAdapter->sharedSystemMemorySize))
        {
            BestAdapter = &Adapter;
            BestArchitectureRank = ArchitectureRank;
        }
    }

    if (!BestAdapter)
        return false;

    OutAdapter = *BestAdapter;
    return true;
}

bool FNRIDevice::LoadInterfaces()
{
    if (!Native)
        return false;
    if (nri::nriGetInterface(*Native, "CoreInterface", sizeof(Core), &Core) != nri::Result::SUCCESS)
        return false;
    if (nri::nriGetInterface(*Native, "SwapChainInterface", sizeof(SwapChainInterface), &SwapChainInterface) != nri::Result::SUCCESS)
        return false;
    NativeDesc = Core.GetDeviceDesc(*Native);
    SelectedAdapter = NativeDesc.adapterDesc;
    return true;
}

nri::DescriptorPool* FNRIDevice::CreateCommandDescriptorPool()
{
    if (!Native)
        return nullptr;

    nri::DescriptorPoolDesc Desc{};
    Desc.descriptorSetMaxNum = 4096;
    Desc.samplerMaxNum = 4096;
    Desc.constantBufferMaxNum = 4096;
    Desc.textureMaxNum = 4096;
    Desc.storageTextureMaxNum = 4096;
    Desc.bufferMaxNum = 4096;
    Desc.storageBufferMaxNum = 4096;
    Desc.structuredBufferMaxNum = 4096;
    Desc.storageStructuredBufferMaxNum = 4096;
    Desc.mutableMaxNum = 0;
    Desc.accelerationStructureMaxNum = 0;
    Desc.inputAttachmentMaxNum = 0;
    Desc.flags = nri::DescriptorPoolBits::NONE;

    nri::DescriptorPool* Pool = nullptr;
    if (Core.CreateDescriptorPool(*Native, Desc, Pool) != nri::Result::SUCCESS)
        return nullptr;
    return Pool;
}

void FNRIDevice::ResetCommandDescriptorPool(nri::DescriptorPool* Pool)
{
    if (Native && Pool)
        Core.ResetDescriptorPool(*Pool);
}

void FNRIDevice::DestroyCommandDescriptorPool(nri::DescriptorPool* Pool)
{
    if (Native && Pool)
        Core.DestroyDescriptorPool(Pool);
}

FNRIFence* FNRIDevice::GetQueueRetirementFence(ERHICommandQueueType Type) const
{
    switch (Type)
    {
    case ERHICommandQueueType::Graphics:
        return dynamic_cast<FNRIFence*>(GraphicsRetirementFence.Get());
    case ERHICommandQueueType::Compute:
        return dynamic_cast<FNRIFence*>(ComputeRetirementFence.Get());
    case ERHICommandQueueType::Copy:
        return dynamic_cast<FNRIFence*>(CopyRetirementFence.Get());
    default:
        return nullptr;
    }
}

uint64_t FNRIDevice::GetNextQueueRetirementValue(ERHICommandQueueType Type) const
{
    switch (Type)
    {
    case ERHICommandQueueType::Graphics:
        return LastGraphicsRetirementValue >= std::numeric_limits<uint64_t>::max() - 1
            ? 0 : LastGraphicsRetirementValue + 1;
    case ERHICommandQueueType::Compute:
        return LastComputeRetirementValue >= std::numeric_limits<uint64_t>::max() - 1
            ? 0 : LastComputeRetirementValue + 1;
    case ERHICommandQueueType::Copy:
        return LastCopyRetirementValue >= std::numeric_limits<uint64_t>::max() - 1
            ? 0 : LastCopyRetirementValue + 1;
    default:
        return 0;
    }
}

void FNRIDevice::CommitQueueRetirementValue(ERHICommandQueueType Type, uint64_t Value)
{
    switch (Type)
    {
    case ERHICommandQueueType::Graphics: LastGraphicsRetirementValue = Value; break;
    case ERHICommandQueueType::Compute: LastComputeRetirementValue = Value; break;
    case ERHICommandQueueType::Copy: LastCopyRetirementValue = Value; break;
    default: break;
    }
}

FNRIDevice::FQueueRetirementPoint FNRIDevice::CaptureRetirementPointLocked() const
{
    FQueueRetirementPoint Point;
    const nri::Queue* Queues[3] = {GraphicsQueue, ComputeQueue, CopyQueue};
    const ERHICommandQueueType Types[3] = {
        ERHICommandQueueType::Graphics,
        ERHICommandQueueType::Compute,
        ERHICommandQueueType::Copy
    };

    for (uint32_t Index = 0; Index < 3; ++Index)
    {
        if (!Queues[Index])
            continue;

        FNRIFence* Fence = GetQueueRetirementFence(Types[Index]);
        Point.Values[Index] = Fence ? (
            Index == 0 ? LastGraphicsRetirementValue
            : Index == 1 ? LastComputeRetirementValue
            : LastCopyRetirementValue) : std::numeric_limits<uint64_t>::max();
    }
    return Point;
}

bool FNRIDevice::IsRetirementPointCompleteLocked(const FQueueRetirementPoint& Point) const
{
    const nri::Queue* Queues[3] = {GraphicsQueue, ComputeQueue, CopyQueue};
    const ERHICommandQueueType Types[3] = {
        ERHICommandQueueType::Graphics,
        ERHICommandQueueType::Compute,
        ERHICommandQueueType::Copy
    };

    for (uint32_t Index = 0; Index < 3; ++Index)
    {
        const uint64_t RequiredValue = Point.Values[Index];
        if (RequiredValue == 0)
            continue;
        if (RequiredValue == std::numeric_limits<uint64_t>::max() || !Queues[Index])
            return false;

        FNRIFence* Fence = GetQueueRetirementFence(Types[Index]);
        if (!Fence || Fence->GetCompletedValue() < RequiredValue)
            return false;
    }
    return true;
}

void FNRIDevice::CollectDeferredResourcesLocked()
{
    for (size_t Index = DeferredPipelines.size(); Index-- > 0;)
    {
        const FDeferredNativeObject<nri::Pipeline>& Object = DeferredPipelines[Index];
        if (IsRetirementPointCompleteLocked(Object.RetirementPoint))
        {
            if (Object.Native) Core.DestroyPipeline(Object.Native);
            DeferredPipelines.erase(DeferredPipelines.begin() + static_cast<std::ptrdiff_t>(Index));
        }
    }
    for (size_t Index = DeferredPipelineLayouts.size(); Index-- > 0;)
    {
        const FDeferredNativeObject<nri::PipelineLayout>& Object = DeferredPipelineLayouts[Index];
        if (IsRetirementPointCompleteLocked(Object.RetirementPoint))
        {
            if (Object.Native) Core.DestroyPipelineLayout(Object.Native);
            DeferredPipelineLayouts.erase(DeferredPipelineLayouts.begin() + static_cast<std::ptrdiff_t>(Index));
        }
    }
    for (size_t Index = DeferredDescriptors.size(); Index-- > 0;)
    {
        const FDeferredNativeObject<nri::Descriptor>& Object = DeferredDescriptors[Index];
        if (IsRetirementPointCompleteLocked(Object.RetirementPoint))
        {
            if (Object.Native) Core.DestroyDescriptor(Object.Native);
            DeferredDescriptors.erase(DeferredDescriptors.begin() + static_cast<std::ptrdiff_t>(Index));
        }
    }
    for (size_t Index = DeferredBuffers.size(); Index-- > 0;)
    {
        const FDeferredNativeObject<nri::Buffer>& Object = DeferredBuffers[Index];
        if (IsRetirementPointCompleteLocked(Object.RetirementPoint))
        {
            if (Object.Native) Core.DestroyBuffer(Object.Native);
            DeferredBuffers.erase(DeferredBuffers.begin() + static_cast<std::ptrdiff_t>(Index));
        }
    }
    for (size_t Index = DeferredTextures.size(); Index-- > 0;)
    {
        const FDeferredNativeObject<nri::Texture>& Object = DeferredTextures[Index];
        if (IsRetirementPointCompleteLocked(Object.RetirementPoint))
        {
            if (Object.Native) Core.DestroyTexture(Object.Native);
            DeferredTextures.erase(DeferredTextures.begin() + static_cast<std::ptrdiff_t>(Index));
        }
    }
}

FDeferredCollectionDiagnostics FNRIDevice::CollectDeferredResources(bool bCaptureDiagnostics)
{
    FDeferredCollectionDiagnostics Diagnostics;
    const double LockStartSeconds =
        bCaptureDiagnostics ? FPlatformTime::Seconds() : 0.0;
    std::unique_lock<std::mutex> Lock(ApiMutex);
    const double LockAcquiredSeconds =
        bCaptureDiagnostics ? FPlatformTime::Seconds() : 0.0;
    if (bCaptureDiagnostics)
        Diagnostics.MutexWaitMilliseconds =
            (LockAcquiredSeconds - LockStartSeconds) * 1000.0;

    const double CollectionStartSeconds =
        bCaptureDiagnostics ? FPlatformTime::Seconds() : 0.0;
    if (bCaptureDiagnostics)
    {
        const size_t DeferredCountBefore =
            DeferredPipelines.size() + DeferredPipelineLayouts.size()
            + DeferredDescriptors.size() + DeferredBuffers.size() + DeferredTextures.size();
        CollectDeferredResourcesLocked();
        const size_t DeferredCountAfter =
            DeferredPipelines.size() + DeferredPipelineLayouts.size()
            + DeferredDescriptors.size() + DeferredBuffers.size() + DeferredTextures.size();
        Diagnostics.ObjectsExamined = static_cast<uint64_t>(DeferredCountBefore);
        Diagnostics.ObjectsDestroyed = static_cast<uint64_t>(
            DeferredCountBefore - DeferredCountAfter);
    }
    else
    {
        CollectDeferredResourcesLocked();
    }
    if (bCaptureDiagnostics)
        Diagnostics.CollectionMilliseconds =
            (FPlatformTime::Seconds() - CollectionStartSeconds) * 1000.0;
    return Diagnostics;
}

void FNRIDevice::DestroyDeferredResourcesLocked()
{
    for (const auto& Object : DeferredPipelines)
        if (Object.Native) Core.DestroyPipeline(Object.Native);
    DeferredPipelines.clear();

    for (const auto& Object : DeferredPipelineLayouts)
        if (Object.Native) Core.DestroyPipelineLayout(Object.Native);
    DeferredPipelineLayouts.clear();

    for (const auto& Object : DeferredDescriptors)
        if (Object.Native) Core.DestroyDescriptor(Object.Native);
    DeferredDescriptors.clear();

    for (const auto& Object : DeferredBuffers)
        if (Object.Native) Core.DestroyBuffer(Object.Native);
    DeferredBuffers.clear();

    for (const auto& Object : DeferredTextures)
        if (Object.Native) Core.DestroyTexture(Object.Native);
    DeferredTextures.clear();
}

void FNRIDevice::DeferDescriptorDestroy(nri::Descriptor* Descriptor)
{
    if (!Descriptor)
        return;
    std::lock_guard<std::mutex> Lock(ApiMutex);
    DeferredDescriptors.push_back({Descriptor, CaptureRetirementPointLocked()});
    CollectDeferredResourcesLocked();
}

void FNRIDevice::DeferBufferDestroy(nri::Buffer* Buffer)
{
    if (!Buffer)
        return;
    std::lock_guard<std::mutex> Lock(ApiMutex);
    DeferredBuffers.push_back({Buffer, CaptureRetirementPointLocked()});
    CollectDeferredResourcesLocked();
}

void FNRIDevice::DeferTextureDestroy(nri::Texture* Texture)
{
    if (!Texture)
        return;
    std::lock_guard<std::mutex> Lock(ApiMutex);
    DeferredTextures.push_back({Texture, CaptureRetirementPointLocked()});
    CollectDeferredResourcesLocked();
}

void FNRIDevice::DeferPipelineDestroy(nri::Pipeline* Pipeline)
{
    if (!Pipeline)
        return;
    std::lock_guard<std::mutex> Lock(ApiMutex);
    DeferredPipelines.push_back({Pipeline, CaptureRetirementPointLocked()});
    CollectDeferredResourcesLocked();
}

void FNRIDevice::DeferPipelineLayoutDestroy(nri::PipelineLayout* Layout)
{
    if (!Layout)
        return;
    std::lock_guard<std::mutex> Lock(ApiMutex);
    DeferredPipelineLayouts.push_back({Layout, CaptureRetirementPointLocked()});
    CollectDeferredResourcesLocked();
}

bool FNRIDevice::Initialize(const FRHIDeviceDesc& Desc)
{
    Shutdown();

    ERHIGraphicsAPI RequestedAPI = Desc.GraphicsAPI;
    if (RequestedAPI == ERHIGraphicsAPI::Default)
    {
#if defined(_WIN32)
        RequestedAPI = ERHIGraphicsAPI::Direct3D12;
#else
        RequestedAPI = ERHIGraphicsAPI::Vulkan;
#endif
    }

    const nri::GraphicsAPI NriAPI = ToNriGraphicsAPI(RequestedAPI);
    if (NriAPI == nri::GraphicsAPI::NONE)
        return false;

    nri::AdapterDesc Adapter{};
    if (!SelectAdapter(Desc, NriAPI, Adapter))
        return false;

    std::vector<nri::QueueFamilyDesc> QueueFamilies;
    const auto AddQueueFamily = [&Adapter, &QueueFamilies](nri::QueueType Type)
    {
        const uint32_t QueueIndex = static_cast<uint32_t>(Type);
        if (QueueIndex >= static_cast<uint32_t>(nri::QueueType::MAX_NUM)
            || Adapter.queueNum[QueueIndex] == 0)
        {
            return;
        }

        nri::QueueFamilyDesc QueueFamily{};
        QueueFamily.queueType = Type;
        QueueFamily.queueNum = 1;
        QueueFamilies.push_back(QueueFamily);
    };
    AddQueueFamily(nri::QueueType::GRAPHICS);
    AddQueueFamily(nri::QueueType::COMPUTE);
    AddQueueFamily(nri::QueueType::COPY);
    if (QueueFamilies.empty())
        return false;

    nri::DeviceCreationDesc CreateDesc{};
    CreateDesc.graphicsAPI = NriAPI;
    CreateDesc.adapterDesc = &Adapter;
    CreateDesc.queueFamilies = QueueFamilies.data();
    CreateDesc.queueFamilyNum = static_cast<uint32_t>(QueueFamilies.size());
    // Keep validation backend-neutral. NRI owns native API validation setup;
    // this switch enables NRI's validation layer without asking the engine to
    // initialize or configure API-specific debug runtimes.
    CreateDesc.enableNRIValidation = Desc.bEnableDebug;
    CreateDesc.enableGraphicsAPIValidation = false;
    CreateDesc.enableD3D12GpuBasedValidation = false;
    CreateDesc.callbackInterface.AbortExecution = IgnoreNRIAbortExecution;

    const nri::Result CreateResult = nri::nriCreateDevice(CreateDesc, Native);
    if (CreateResult != nri::Result::SUCCESS || !Native)
    {
        Native = nullptr;
        return false;
    }

    if (!LoadInterfaces())
    {
        Shutdown();
        return false;
    }

    nri::Queue* Queue = nullptr;
    if (Core.GetQueue(*Native, nri::QueueType::GRAPHICS, 0, Queue) == nri::Result::SUCCESS)
    {
        GraphicsQueue = Queue;
        GraphicsQueueWrapper = TUniquePtr<FNRIQueue>(new FNRIQueue(*this, Queue, ERHICommandQueueType::Graphics));
    }
    if (Core.GetQueue(*Native, nri::QueueType::COMPUTE, 0, Queue) == nri::Result::SUCCESS)
    {
        ComputeQueue = Queue;
        ComputeQueueWrapper = TUniquePtr<FNRIQueue>(new FNRIQueue(*this, Queue, ERHICommandQueueType::Compute));
    }
    if (Core.GetQueue(*Native, nri::QueueType::COPY, 0, Queue) == nri::Result::SUCCESS)
    {
        CopyQueue = Queue;
        CopyQueueWrapper = TUniquePtr<FNRIQueue>(new FNRIQueue(*this, Queue, ERHICommandQueueType::Copy));
    }

    if (!GraphicsQueue)
    {
        Shutdown();
        return false;
    }

    // Each active queue signals its own timeline on every submission. Deferred
    // native resources are released once all queues pass the snapshot captured
    // when their wrappers were destroyed.
    GraphicsRetirementFence = CreateFence();
    if (ComputeQueue)
        ComputeRetirementFence = CreateFence();
    if (CopyQueue)
        CopyRetirementFence = CreateFence();
    LastGraphicsRetirementValue = 0;
    LastComputeRetirementValue = 0;
    LastCopyRetirementValue = 0;

    if (!GraphicsRetirementFence.IsValid()
        || (ComputeQueue && !ComputeRetirementFence.IsValid())
        || (CopyQueue && !CopyRetirementFence.IsValid()))
    {
        TELOS_LOG(LogCore, Warning,
            "[RHI] Failed to create one or more queue retirement timelines; affected deferred resources "
            "will remain queued until device idle.");
    }

    TELOS_LOG(LogCore, Info, "[RHI] NRI initialized {}.", GetGraphicsAPI() == ERHIGraphicsAPI::Vulkan ? "Vulkan" :
        (GetGraphicsAPI() == ERHIGraphicsAPI::Direct3D12 ? "Direct3D 12" : "Direct3D 11"));
    return true;
}

void FNRIDevice::Shutdown()
{
    if (!Native)
        return;

    WaitIdle();
    GraphicsRetirementFence.Reset();
    ComputeRetirementFence.Reset();
    CopyRetirementFence.Reset();
    LastGraphicsRetirementValue = 0;
    LastComputeRetirementValue = 0;
    LastCopyRetirementValue = 0;
    GraphicsQueueWrapper.Reset();
    ComputeQueueWrapper.Reset();
    CopyQueueWrapper.Reset();
    GraphicsQueue = nullptr;
    ComputeQueue = nullptr;
    CopyQueue = nullptr;
    nri::nriDestroyDevice(Native);
    Native = nullptr;
    Core = {};
    SwapChainInterface = {};
    NativeDesc = {};
    SelectedAdapter = {};
}

ERHIGraphicsAPI FNRIDevice::GetGraphicsAPI() const
{
    return Native ? FromNriGraphicsAPI(NativeDesc.graphicsAPI) : ERHIGraphicsAPI::Default;
}

FRHIAdapterInfo FNRIDevice::GetAdapterInfo() const
{
    FRHIAdapterInfo Result{};
    if (!Native)
        return Result;
    Result.bIsKnown = true;
    Result.Name = FString(SelectedAdapter.name);
    switch (SelectedAdapter.vendor)
    {
    case nri::Vendor::NVIDIA: Result.Vendor = ERHIVendor::Nvidia; break;
    case nri::Vendor::AMD: Result.Vendor = ERHIVendor::AMD; break;
    case nri::Vendor::INTEL: Result.Vendor = ERHIVendor::Intel; break;
    default: Result.Vendor = ERHIVendor::Unknown; break;
    }
    Result.DeviceID = SelectedAdapter.deviceId;
    Result.DriverVersion = SelectedAdapter.driverVersion;
    Result.DedicatedVideoMemory = SelectedAdapter.videoMemorySize;
    Result.SharedSystemMemory = SelectedAdapter.sharedSystemMemorySize;
    Result.UIDHigh = SelectedAdapter.uid.high;
    Result.UIDLow = SelectedAdapter.uid.low;
    return Result;
}

FRHIDeviceCapabilities FNRIDevice::GetCapabilities() const
{
    FRHIDeviceCapabilities Result{};
    if (!Native)
        return Result;

    Result.bIsKnown = true;
    Result.bGraphicsQueue = GraphicsQueue != nullptr;
    Result.bComputeQueue = ComputeQueue != nullptr;
    Result.bCopyQueue = CopyQueue != nullptr;
    Result.bGraphicsComputeQueueAliased = GraphicsQueue && ComputeQueue && GraphicsQueue == ComputeQueue;
    Result.bGraphicsCopyQueueAliased = GraphicsQueue && CopyQueue && GraphicsQueue == CopyQueue;
    Result.bComputeCopyQueueAliased = ComputeQueue && CopyQueue && ComputeQueue == CopyQueue;
    Result.bComputeShaders = NativeDesc.shaderStage.compute.workGroupInvocationMaxNum > 0;
    Result.bGeometryShaders = NativeDesc.features.geometryShader;
    Result.bTessellationShaders = NativeDesc.features.tessellationShader;
    // These operations are part of NRI's command interface and are implemented
    // by this adapter. Multi-draw still obeys the device's native draw count cap.
    Result.bIndirectDraw = GraphicsQueue != nullptr;
    Result.bInstancing = GraphicsQueue != nullptr;
    Result.bMultiDrawIndirect = GraphicsQueue != nullptr
        && NativeDesc.other.drawIndirectMaxNum > 1;
    Result.bUniformBuffers = NativeDesc.descriptorSet.constantBufferMaxNum > 0;
    // DeviceDesc reports storage-buffer descriptor capacity independently
    // of the typed/structured view representation used by individual bindings.
    Result.bStorageBuffers = NativeDesc.descriptorSet.storageBufferMaxNum > 0;
    Result.bStorageTextures = NativeDesc.descriptorSet.storageTextureMaxNum > 0;
    Result.bTextureArrays = NativeDesc.dimensions.textureLayerMaxNum > 1;
    Result.bTexture3D = NativeDesc.dimensions.texture3DMaxDim > 1;
    Result.bSamplerObjects = NativeDesc.descriptorSet.samplerMaxNum > 0;
    // NRI does not expose a separate independent-blend capability bit in
    // DeviceDesc; advertise it conservatively until a precise query is available.
    Result.bIndependentBlend = false;
    Result.bTimelineFences = true;
    Result.MaxComputeBindings = NativeDesc.descriptorSet.storageBufferMaxNum
        + NativeDesc.descriptorSet.storageTextureMaxNum;
    Result.MaxUniformBufferBindings = NativeDesc.descriptorSet.constantBufferMaxNum;
    Result.MaxStorageBufferBindings = NativeDesc.descriptorSet.storageBufferMaxNum;
    Result.MaxStorageTextureBindings = NativeDesc.descriptorSet.storageTextureMaxNum;
    Result.MaxSamplerBindings = NativeDesc.descriptorSet.samplerMaxNum;
    Result.MaxTextureDimension2D = NativeDesc.dimensions.texture2DMaxDim;
    Result.MaxTextureDimension3D = NativeDesc.dimensions.texture3DMaxDim;
    Result.MaxTextureArrayLayers = NativeDesc.dimensions.textureLayerMaxNum;
    Result.MaxBufferSize = NativeDesc.memory.bufferMaxSize;
    Result.MaxColorAttachments = NativeDesc.shaderStage.fragment.attachmentMaxNum;
    Result.MaxVertexBindings = NativeDesc.shaderStage.vertex.streamMaxNum;
    Result.MaxVertexAttributes = NativeDesc.shaderStage.vertex.attributeMaxNum;
    Result.TextureTransferRowPitchAlignment = std::max(1u, NativeDesc.memoryAlignment.uploadBufferTextureRow);
    Result.TextureTransferSlicePitchAlignment = std::max(1u, NativeDesc.memoryAlignment.uploadBufferTextureSlice);
    Result.ConstantBufferOffsetAlignment = std::max(1u, NativeDesc.memoryAlignment.constantBufferOffset);
    Result.SupportedSampleCounts = 1u << 1; // Per-format multisampling is queried separately.
    return Result;
}

FRHIFormatCapabilities FNRIDevice::GetFormatCapabilities(ERHIFormat Format) const
{
    FRHIFormatCapabilities Result{};
    if (!Native || Format == ERHIFormat::Unknown)
        return Result;

    const nri::FormatSupportBits Support = Core.GetFormatSupport(*Native, ToNriFormat(Format));
    const uint32_t Bits = static_cast<uint32_t>(Support);
    Result.bIsKnown = true;
    Result.bSampled = (Bits & static_cast<uint32_t>(nri::FormatSupportBits::TEXTURE)) != 0;

    // D3D12 uses a typeless backing resource for sampleable depth textures.
    // NRI v192 creates a D32_FLOAT DSV, but patches its shader-resource view
    // to R32_FLOAT. Querying GetFormatSupport(D32_SFLOAT) only inspects the
    // typed DSV format and can therefore hide the valid sampled SRV path.
    // Check the actual compatible SRV format used by NRI on D3D12.
    if (GetGraphicsAPI() == ERHIGraphicsAPI::Direct3D12
        && Format == ERHIFormat::D32Float)
    {
        const uint32_t DepthShaderViewBits = static_cast<uint32_t>(
            Core.GetFormatSupport(*Native, nri::Format::R32_SFLOAT));
        Result.bSampled =
            (DepthShaderViewBits & static_cast<uint32_t>(nri::FormatSupportBits::TEXTURE)) != 0;
    }
    Result.bStorage = (Bits & static_cast<uint32_t>(nri::FormatSupportBits::STORAGE_TEXTURE)) != 0;
    Result.bRenderTarget = (Bits & static_cast<uint32_t>(nri::FormatSupportBits::COLOR_ATTACHMENT)) != 0;
    Result.bDepthStencil = (Bits & static_cast<uint32_t>(nri::FormatSupportBits::DEPTH_STENCIL_ATTACHMENT)) != 0;
    Result.bBlendable = (Bits & static_cast<uint32_t>(nri::FormatSupportBits::BLEND)) != 0;
    Result.bResolve = (Bits & static_cast<uint32_t>(nri::FormatSupportBits::MULTISAMPLE_RESOLVE)) != 0;
    // NRI's format support interface has no separate linear-filtering bit.
    // Do not claim filterability from sampled-view support alone.
    Result.bFilterable = false;
    Result.SupportedSampleCounts = ToSampleCountMask(Bits);
    if (Result.bResolve)
    {
        const nri::DeviceDesc& Desc = Core.GetDeviceDesc(*Native);
        const nri::ResolveOpBits Modes = Result.bDepthStencil
            ? Desc.resolve.command.depth : Desc.resolve.command.color;
        const uint32_t NativeModes = static_cast<uint32_t>(Modes);
        if (NativeModes & static_cast<uint32_t>(nri::ResolveOpBits::AVERAGE))
            Result.SupportedResolveModes |= 1u << static_cast<uint32_t>(ERHIResolveMode::Average);
        if (NativeModes & static_cast<uint32_t>(nri::ResolveOpBits::MIN))
            Result.SupportedResolveModes |= 1u << static_cast<uint32_t>(ERHIResolveMode::Minimum);
        if (NativeModes & static_cast<uint32_t>(nri::ResolveOpBits::MAX))
            Result.SupportedResolveModes |= 1u << static_cast<uint32_t>(ERHIResolveMode::Maximum);
        if (NativeModes & static_cast<uint32_t>(nri::ResolveOpBits::SAMPLE_ZERO))
            Result.SupportedResolveModes |= 1u << static_cast<uint32_t>(ERHIResolveMode::SampleZero);
        Result.bResolve = Result.SupportedResolveModes != 0;
    }
    return Result;
}

TUniquePtr<IRHIBuffer> FNRIDevice::CreateBuffer(const FRHIBufferCreateDesc& Desc, const void* InitialData)
{
    if (!Native || !Desc.IsValid() || Desc.Size > NativeDesc.memory.bufferMaxSize)
        return {};

    nri::BufferDesc NativeDesc{};
    NativeDesc.size = Desc.Size;
    NativeDesc.structureStride = 0;
    // Storage buffers may be viewed as typed, structured, or byte-address
    // resources according to their shader binding layout. Keep the native
    // allocation flexible; each immutable binding selects its exact view type.
    NativeDesc.byteAddress = RHIHasFlag(Desc.Usage, ERHIBufferUsageFlags::Storage);
    NativeDesc.usage = nri::BufferUsageBits::NONE;
    if (RHIHasFlag(Desc.Usage, ERHIBufferUsageFlags::Vertex))
        NativeDesc.usage |= nri::BufferUsageBits::VERTEX;
    if (RHIHasFlag(Desc.Usage, ERHIBufferUsageFlags::Index))
        NativeDesc.usage |= nri::BufferUsageBits::INDEX;
    if (RHIHasFlag(Desc.Usage, ERHIBufferUsageFlags::Constant))
        NativeDesc.usage |= nri::BufferUsageBits::CONSTANT;
    if (RHIHasFlag(Desc.Usage, ERHIBufferUsageFlags::Storage))
        NativeDesc.usage |= nri::BufferUsageBits::SHADER_RESOURCE
            | nri::BufferUsageBits::SHADER_RESOURCE_STORAGE;
    if (RHIHasFlag(Desc.Usage, ERHIBufferUsageFlags::Indirect))
        NativeDesc.usage |= nri::BufferUsageBits::ARGUMENT;
    if (Desc.bHostReadable && InitialData)
        return {};
    const nri::MemoryLocation Location = Desc.bHostReadable
        ? nri::MemoryLocation::HOST_READBACK
        : ((Desc.bHostVisible || InitialData != nullptr)
            ? nri::MemoryLocation::HOST_UPLOAD : nri::MemoryLocation::DEVICE);

    nri::Buffer* Buffer = nullptr;
    if (Core.CreateCommittedBuffer(*Native, Location, 0.0f, NativeDesc, Buffer) != nri::Result::SUCCESS || !Buffer)
        return {};

    TUniquePtr<IRHIBuffer> Result(new FNRIBuffer(*this, Buffer, Desc, Location));
    if (InitialData && !static_cast<FNRIBuffer*>(Result.Get())->Update(0, InitialData, Desc.Size))
        return {};
    return Result;
}

TUniquePtr<IRHITexture> FNRIDevice::CreateTexture(const FRHITextureDesc& Desc)
{
    if (!Native || !Desc.IsValid() || Desc.SampleCount > 31
        || (Desc.Dimension == ERHITextureDimension::Texture1D
            && Desc.Width > NativeDesc.dimensions.texture1DMaxDim)
        || ((Desc.Dimension == ERHITextureDimension::Texture2D
                || Desc.Dimension == ERHITextureDimension::TextureCube)
            && (Desc.Width > NativeDesc.dimensions.texture2DMaxDim
                || Desc.Height > NativeDesc.dimensions.texture2DMaxDim))
        || (Desc.Dimension == ERHITextureDimension::Texture3D
            && (Desc.Width > NativeDesc.dimensions.texture3DMaxDim
                || Desc.Height > NativeDesc.dimensions.texture3DMaxDim
                || Desc.Depth > NativeDesc.dimensions.texture3DMaxDim))
        || Desc.ArrayLayers > NativeDesc.dimensions.textureLayerMaxNum)
        return {};

    const FRHIFormatCapabilities FormatCaps = GetFormatCapabilities(Desc.Format);
    if (!FormatCaps.bIsKnown
        || (!FormatCaps.bSampled && !FormatCaps.bRenderTarget && !FormatCaps.bDepthStencil && !FormatCaps.bStorage)
        || !(FormatCaps.SupportedSampleCounts & (1u << Desc.SampleCount))
        || (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::ShaderResource) && !FormatCaps.bSampled)
        || (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::RenderTarget) && !FormatCaps.bRenderTarget)
        || (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::DepthStencil) && !FormatCaps.bDepthStencil)
        || (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::Storage) && !FormatCaps.bStorage))
    {
        TELOS_LOG(LogCore, Error,
            "[RHI] NRI rejected texture format/usage/sample request (format={}, usage={}, samples={}, supportedSamples={}, sampled={}, color={}, depth={}, storage={}).",
            static_cast<uint32_t>(Desc.Format), static_cast<uint32_t>(Desc.UsageFlags),
            Desc.SampleCount, FormatCaps.SupportedSampleCounts, FormatCaps.bSampled,
            FormatCaps.bRenderTarget, FormatCaps.bDepthStencil, FormatCaps.bStorage);
        return {};
    }

    nri::TextureDesc NativeDesc{};
    NativeDesc.type = Desc.Dimension == ERHITextureDimension::Texture1D
        ? nri::TextureType::TEXTURE_1D
        : (Desc.Dimension == ERHITextureDimension::Texture3D
            ? nri::TextureType::TEXTURE_3D : nri::TextureType::TEXTURE_2D);
    NativeDesc.format = ToNriFormat(Desc.Format);
    NativeDesc.width = static_cast<nri::Dim_t>(Desc.Width);
    NativeDesc.height = static_cast<nri::Dim_t>(Desc.Height);
    NativeDesc.depth = static_cast<nri::Dim_t>(Desc.Depth);
    NativeDesc.mipNum = static_cast<nri::Dim_t>(Desc.NumMips);
    NativeDesc.layerNum = static_cast<nri::Dim_t>(Desc.ArrayLayers);
    NativeDesc.sampleNum = static_cast<nri::Sample_t>(Desc.SampleCount);
    NativeDesc.usage = nri::TextureUsageBits::NONE;
    if (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::ShaderResource))
        NativeDesc.usage |= nri::TextureUsageBits::SHADER_RESOURCE;
    if (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::Storage))
        NativeDesc.usage |= nri::TextureUsageBits::SHADER_RESOURCE_STORAGE;
    if (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::RenderTarget))
        NativeDesc.usage |= nri::TextureUsageBits::COLOR_ATTACHMENT;
    if (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::DepthStencil))
        NativeDesc.usage |= nri::TextureUsageBits::DEPTH_STENCIL_ATTACHMENT;
    if (RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::TransferSource)
        || RHIHasFlag(Desc.UsageFlags, ERHITextureUsageFlags::TransferDestination))
        NativeDesc.usage |= nri::TextureUsageBits::HOST_TRANSFER;
    nri::Texture* Texture = nullptr;
    const nri::Result CreateResult =
        Core.CreateCommittedTexture(*Native, nri::MemoryLocation::DEVICE, 0.0f, NativeDesc, Texture);
    if (CreateResult != nri::Result::SUCCESS || !Texture)
    {
        TELOS_LOG(LogCore, Error, "[RHI] NRI native texture creation failed (format={}, result={}).",
            static_cast<uint32_t>(Desc.Format), static_cast<uint32_t>(CreateResult));
        return {};
    }
    return TUniquePtr<IRHITexture>(new FNRITexture(*this, Texture, Desc, true));
}

TUniquePtr<IRHITextureView> FNRIDevice::CreateTextureView(const FRHITextureViewDesc& Desc)
{
    auto* Texture = dynamic_cast<FNRITexture*>(Desc.Texture);
    if (!Native || !Texture || Texture->GetDevice() != this || !Texture->IsValid() || !Desc.IsValid())
        return {};
    TUniquePtr<FNRITextureView> View(new FNRITextureView(*this, *Texture, Desc));
    if (!View->Initialize())
        return {};
    return TUniquePtr<IRHITextureView>(View.Release());
}

TUniquePtr<IRHISampler> FNRIDevice::CreateSampler(const FRHISamplerDesc& Desc)
{
    if (!Native)
        return {};

    nri::SamplerDesc NativeDesc{};
    NativeDesc.filters.min = Desc.MinFilter == ERHIFilter::Nearest ? nri::Filter::NEAREST : nri::Filter::LINEAR;
    NativeDesc.filters.mag = Desc.MagFilter == ERHIFilter::Nearest ? nri::Filter::NEAREST : nri::Filter::LINEAR;
    NativeDesc.filters.mip = Desc.MipFilter == ERHIFilter::Nearest ? nri::Filter::NEAREST : nri::Filter::LINEAR;
    NativeDesc.filters.op = nri::FilterOp::AVERAGE;
    NativeDesc.anisotropy = static_cast<uint8_t>(std::clamp(Desc.MaxAnisotropy, 1.0f, 255.0f));
    NativeDesc.mipBias = 0.0f;
    NativeDesc.mipMin = Desc.MinLod;
    NativeDesc.mipMax = Desc.MaxLod;
    NativeDesc.addressModes.u = static_cast<nri::AddressMode>(static_cast<uint8_t>(Desc.AddressU));
    NativeDesc.addressModes.v = static_cast<nri::AddressMode>(static_cast<uint8_t>(Desc.AddressV));
    NativeDesc.addressModes.w = static_cast<nri::AddressMode>(static_cast<uint8_t>(Desc.AddressW));
    NativeDesc.compareOp = Desc.bComparison ? ToNriCompare(Desc.CompareFunction) : nri::CompareOp::NONE;
    NativeDesc.borderColor.f = { 0.0f, 0.0f, 0.0f, 0.0f };

    nri::Descriptor* Sampler = nullptr;
    if (Core.CreateSampler(*Native, NativeDesc, Sampler) != nri::Result::SUCCESS || !Sampler)
        return {};
    return TUniquePtr<IRHISampler>(new FNRISampler(*this, Sampler, Desc));
}

TUniquePtr<IRHIShaderModule> FNRIDevice::CreateShaderModule(const FRHIShaderModuleDesc& Desc)
{
    if (!Native || !Desc.IsValid())
        return {};

    const ERHIShaderBinaryFormat ExpectedFormat =
        GetGraphicsAPI() == ERHIGraphicsAPI::Vulkan ? ERHIShaderBinaryFormat::SPIRV
        : (GetGraphicsAPI() == ERHIGraphicsAPI::Direct3D11 ? ERHIShaderBinaryFormat::DXBC
            : ERHIShaderBinaryFormat::DXIL);
    if (Desc.Format != ExpectedFormat)
        return {};

    TUniquePtr<FNRIShaderModule> Module(new FNRIShaderModule(Desc));
    if (!Module->IsValid())
        return {};
    return TUniquePtr<IRHIShaderModule>(Module.Release());
}

TUniquePtr<IRHIResourceLayout> FNRIDevice::CreateResourceLayout(const FRHIResourceLayoutDesc& Desc)
{
    if (!Native)
        return {};
    for (int32_t BindingIndex = 0; BindingIndex < Desc.Bindings.Num(); ++BindingIndex)
    {
        const FRHIResourceBindingDesc& Binding = Desc.Bindings[BindingIndex];
        if (Binding.ArrayCount != 1)
            return {};
        if (Binding.RegisterSpace != Desc.RegisterSpace)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI] Resource layout space {} contains binding '{}' declared in space {}.",
                Desc.RegisterSpace, Binding.Name.CStr(), Binding.RegisterSpace);
            return {};
        }
        for (int32_t PreviousIndex = 0; PreviousIndex < BindingIndex; ++PreviousIndex)
        {
            const FRHIResourceBindingDesc& Previous = Desc.Bindings[PreviousIndex];
            if (Previous.Binding == Binding.Binding)
            {
                TELOS_LOG(LogCore, Error,
                    "[RHI/NRI] Resource layout space {} has duplicate binding {} ('{}' and '{}').",
                    Desc.RegisterSpace, Binding.Binding,
                    Previous.Name.CStr(), Binding.Name.CStr());
                return {};
            }
        }
    }
    return TUniquePtr<IRHIResourceLayout>(new FNRIResourceLayout(Desc));
}

TUniquePtr<IRHIBindingSet> FNRIDevice::CreateBindingSet(const FRHIBindingSetDesc& Desc)
{
    if (!Native || !Desc.Layout)
        return {};
    const FRHIResourceLayoutDesc& LayoutDesc = Desc.Layout->GetDesc();
    for (const FRHIBindingResource& Resource : Desc.Resources)
    {
        if (Resource.RegisterSpace != LayoutDesc.RegisterSpace)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI] Binding set resource space {} does not match layout space {}.",
                Resource.RegisterSpace, LayoutDesc.RegisterSpace);
            return {};
        }
        bool bFoundBinding = false;
        for (const FRHIResourceBindingDesc& Binding : LayoutDesc.Bindings)
            if (Binding.Binding == Resource.Binding)
            {
                bFoundBinding = true;
                break;
            }
        if (!bFoundBinding)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI] Binding set resource binding {} does not exist in layout space {}.",
                Resource.Binding, LayoutDesc.RegisterSpace);
            return {};
        }
    }
    return TUniquePtr<IRHIBindingSet>(new FNRIBindingSet(Desc));
}

bool FNRIDevice::AllocateDescriptorSet(
    nri::DescriptorPool* Pool,
    FNRIPipelineLayout& Layout,
    uint32_t SetIndex,
    nri::DescriptorSet*& OutSet)
{
    OutSet = nullptr;
    if (!Native || !Pool || !Layout.IsValid()
        || SetIndex >= Layout.GetNativeSetCount())
        return false;

    const nri::Result Result = Core.AllocateDescriptorSets(*Pool,
        *Layout.GetNative(), SetIndex, &OutSet, 1, 0);
    return Result == nri::Result::SUCCESS && OutSet != nullptr;
}

TUniquePtr<IRHIGraphicsPipeline> FNRIDevice::CreateGraphicsPipeline(const FRHIGraphicsPipelineDesc& Desc)
{
    if (!Native || !Desc.IsValid())
        return {};
    auto* VertexShader = dynamic_cast<FNRIShaderModule*>(Desc.VertexShader);
    auto* FragmentShader = dynamic_cast<FNRIShaderModule*>(Desc.FragmentShader);
    if (!VertexShader || !FragmentShader || !VertexShader->IsValid() || !FragmentShader->IsValid())
        return {};

    TUniquePtr<FNRIPipelineLayout> Layout(new FNRIPipelineLayout(*this));
    if (!Layout->Initialize(Desc.ResourceLayouts))
        return {};

    std::vector<nri::ShaderDesc> Shaders(2);
    const FRHIShaderModuleDesc& V = VertexShader->GetDesc();
    Shaders[0].stage = nri::StageBits::VERTEX_SHADER;
    Shaders[0].bytecode = V.Code;
    Shaders[0].size = V.CodeSize;
    Shaders[0].entryPointName = V.EntryPoint;

    const FRHIShaderModuleDesc& F = FragmentShader->GetDesc();
    Shaders[1].stage = nri::StageBits::FRAGMENT_SHADER;
    Shaders[1].bytecode = F.Code;
    Shaders[1].size = F.CodeSize;
    Shaders[1].entryPointName = F.EntryPoint;

    std::vector<nri::VertexStreamDesc> Streams;
    std::vector<nri::VertexAttributeDesc> Attributes;
    for (const FRHIVertexStreamDesc& Stream : Desc.VertexStreams)
    {
        nri::VertexStreamDesc NativeStream{};
        NativeStream.bindingSlot = static_cast<uint16_t>(Stream.Binding);
        NativeStream.stepRate = Stream.bPerInstance
            ? nri::VertexStreamStepRate::PER_INSTANCE : nri::VertexStreamStepRate::PER_VERTEX;
        NativeStream.stride = static_cast<uint16_t>(Stream.Stride);
        Streams.push_back(NativeStream);
    }
    for (const FRHIVertexAttributeDesc& Attribute : Desc.VertexAttributes)
    {
        nri::VertexAttributeDesc NativeAttribute{};
        uint32_t SemanticIndex = 0;
        NativeAttribute.d3d.semanticName = SemanticForLocation(
            SemanticSlotForElement(Attribute.Element), SemanticIndex);
        NativeAttribute.d3d.semanticIndex = SemanticIndex;
        NativeAttribute.vk.location = Attribute.Location;
        NativeAttribute.offset = Attribute.Offset;
        NativeAttribute.format = ToNriVertexFormat(Attribute.Format);
        NativeAttribute.streamIndex = static_cast<uint16_t>(Attribute.Binding);
        if (NativeAttribute.format == nri::Format::UNKNOWN)
            return {};
        Attributes.push_back(NativeAttribute);
    }

    nri::VertexInputDesc VertexInput{};
    VertexInput.attributes = Attributes.empty() ? nullptr : Attributes.data();
    VertexInput.attributeNum = static_cast<uint8_t>(Attributes.size());
    VertexInput.streams = Streams.empty() ? nullptr : Streams.data();
    VertexInput.streamNum = static_cast<uint8_t>(Streams.size());

    nri::InputAssemblyDesc InputAssembly{};
    InputAssembly.topology = ToNriTopology(Desc.Topology);
    InputAssembly.tessControlPointNum = 0;
    InputAssembly.primitiveRestart = nri::PrimitiveRestart::DISABLED;

    nri::RasterizationDesc Rasterization{};
    if (Desc.State.PolygonMode == ERHIPolygonMode::Point)
        return {};
    Rasterization.fillMode = Desc.State.PolygonMode == ERHIPolygonMode::Line
        ? nri::FillMode::WIREFRAME : nri::FillMode::SOLID;
    if (Desc.State.CullMode == ERHICullMode::None)
    {
        Rasterization.cullMode = nri::CullMode::NONE;
    }
    else
    {
        const bool bCullWindingIsFront =
            (Desc.State.CullMode == ERHICullMode::Clockwise)
                == (Desc.State.FrontFace == ERHIFrontFace::Clockwise);
        Rasterization.cullMode = bCullWindingIsFront
            ? nri::CullMode::FRONT : nri::CullMode::BACK;
    }
    Rasterization.frontCounterClockwise =
        Desc.State.FrontFace == ERHIFrontFace::CounterClockwise;
    Rasterization.depthClamp = Desc.State.bDepthClampEnabled;
    Rasterization.depthBias.constant = Desc.State.DepthBiasConstant;
    Rasterization.depthBias.slope = Desc.State.DepthBiasSlope;
    Rasterization.depthBias.clamp = Desc.State.DepthBiasClamp;

    nri::MultisampleDesc Multisample{};
    Multisample.sampleMask = nri::ALL;
    Multisample.sampleNum = Desc.State.SampleCount;
    Multisample.alphaToCoverage = Desc.State.bAlphaToCoverage;
    Multisample.sampleLocations = false;

    std::vector<nri::ColorAttachmentDesc> Colors;
    Colors.reserve(static_cast<size_t>(Desc.ColorFormats.Num()));
    for (int32_t Index = 0; Index < Desc.ColorFormats.Num(); ++Index)
    {
        nri::ColorAttachmentDesc Color{};
        Color.format = ToNriFormat(Desc.ColorFormats[Index]);
        FRHIBlendAttachmentState Blend;
        if (Index < Desc.State.ColorBlendStates.Num())
        {
            Blend = Desc.State.ColorBlendStates[Index];
        }
        else if (Desc.State.bBlendEnabled)
        {
            // Preserve the legacy bBlendEnabled behavior with conventional
            // straight-alpha compositing when no per-target state is provided.
            Blend.bEnabled = true;
            Blend.SourceColor = ERHIBlendFactor::SourceAlpha;
            Blend.DestinationColor = ERHIBlendFactor::OneMinusSourceAlpha;
            Blend.SourceAlpha = ERHIBlendFactor::One;
            Blend.DestinationAlpha = ERHIBlendFactor::OneMinusSourceAlpha;
        }
        Color.blendEnabled = Blend.bEnabled || Desc.State.bBlendEnabled;
        Color.colorBlend.srcFactor = ToNriBlendFactor(Blend.SourceColor);
        Color.colorBlend.dstFactor = ToNriBlendFactor(Blend.DestinationColor);
        Color.colorBlend.op = ToNriBlendOperation(Blend.ColorOperation);
        Color.alphaBlend.srcFactor = ToNriBlendFactor(Blend.SourceAlpha);
        Color.alphaBlend.dstFactor = ToNriBlendFactor(Blend.DestinationAlpha);
        Color.alphaBlend.op = ToNriBlendOperation(Blend.AlphaOperation);
        Color.colorWriteMask = nri::ColorWriteBits::NONE;
        if (RHIHasFlag(Blend.WriteMask, ERHIColorWriteMask::Red)) Color.colorWriteMask |= nri::ColorWriteBits::R;
        if (RHIHasFlag(Blend.WriteMask, ERHIColorWriteMask::Green)) Color.colorWriteMask |= nri::ColorWriteBits::G;
        if (RHIHasFlag(Blend.WriteMask, ERHIColorWriteMask::Blue)) Color.colorWriteMask |= nri::ColorWriteBits::B;
        if (RHIHasFlag(Blend.WriteMask, ERHIColorWriteMask::Alpha)) Color.colorWriteMask |= nri::ColorWriteBits::A;
        Colors.push_back(Color);
    }

    nri::OutputMergerDesc OutputMerger{};
    OutputMerger.colors = Colors.empty() ? nullptr : Colors.data();
    OutputMerger.colorNum = static_cast<uint32_t>(Colors.size());
    OutputMerger.depthStencilFormat = ToNriFormat(Desc.DepthStencilFormat);
    // When depth testing is disabled, use an always-pass comparison and
    // suppress depth writes. This preserves the observable RHI behavior while
    // avoiding NRI's D3D12 translation of CompareOp::NONE to the non-Agility
    // D3D12_COMPARISON_FUNC value 0 in the native PSO descriptor.
    OutputMerger.depth.compareOp = Desc.State.bDepthTest
        ? ToNriCompare(Desc.State.DepthCompare) : nri::CompareOp::ALWAYS;
    OutputMerger.depth.write = Desc.State.bDepthTest && Desc.State.bDepthWrite;
    OutputMerger.depth.boundsTest = false;
    if (Desc.State.bStencilTest)
    {
        const auto SetStencil = [](nri::StencilDesc& Out, const FRHIStencilFaceState& In,
            uint8_t ReadMask, uint8_t WriteMask)
        {
            Out.compareOp = ToNriCompare(In.Compare);
            Out.failOp = ToNriStencilOperation(In.StencilFail);
            Out.depthFailOp = ToNriStencilOperation(In.DepthFail);
            Out.passOp = ToNriStencilOperation(In.Pass);
            Out.writeMask = WriteMask;
            Out.compareMask = ReadMask;
        };
        SetStencil(OutputMerger.stencil.front, Desc.State.FrontStencil,
            Desc.State.StencilReadMask, Desc.State.StencilWriteMask);
        SetStencil(OutputMerger.stencil.back, Desc.State.BackStencil,
            Desc.State.StencilReadMask, Desc.State.StencilWriteMask);
    }

    nri::GraphicsPipelineDesc NativeDesc{};
    NativeDesc.pipelineLayout = Layout->GetNative();
    NativeDesc.vertexInput = Attributes.empty() ? nullptr : &VertexInput;
    NativeDesc.inputAssembly = InputAssembly;
    NativeDesc.rasterization = Rasterization;
    NativeDesc.multisample = &Multisample;
    NativeDesc.outputMerger = OutputMerger;
    NativeDesc.shaders = Shaders.data();
    NativeDesc.shaderNum = static_cast<uint32_t>(Shaders.size());
    NativeDesc.flags = nri::GraphicsPipelineBits::NONE;
    NativeDesc.robustness = nri::Robustness::DEFAULT;

    nri::Pipeline* Pipeline = nullptr;
    const nri::Result PipelineResult = Core.CreateGraphicsPipeline(*Native, NativeDesc, Pipeline);
    if (PipelineResult != nri::Result::SUCCESS || !Pipeline)
    {
        // Keep pipeline-creation diagnostics in the backend-neutral RHI
        // descriptor vocabulary. This identifies the exact engine pipeline
        // that NRI rejected without leaking native API state into RenderCore.
        TELOS_LOG(LogCore, Error,
            "[RHI/NRI] Graphics pipeline creation failed: name='{}', result={}, "
            "VS='{}', PS='{}', topology={}, samples={}, colorAttachments={}, "
            "depthFormat={}, depthTest={}, depthWrite={}, vertexStreams={}, vertexAttributes={}.",
            Desc.DebugName ? Desc.DebugName : "<unnamed>",
            static_cast<uint32_t>(PipelineResult),
            V.DebugName ? V.DebugName : "<unnamed>",
            F.DebugName ? F.DebugName : "<unnamed>",
            static_cast<uint32_t>(Desc.Topology),
            Desc.State.SampleCount,
            Desc.ColorFormats.Num(),
            static_cast<uint32_t>(Desc.DepthStencilFormat),
            Desc.State.bDepthTest,
            Desc.State.bDepthWrite,
            Desc.VertexStreams.Num(),
            Desc.VertexAttributes.Num());
        for (int32_t Index = 0; Index < Desc.ColorFormats.Num(); ++Index)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI]   Color[{}] format={}",
                Index, static_cast<uint32_t>(Desc.ColorFormats[Index]));
        }
        for (const FRHIVertexStreamDesc& Stream : Desc.VertexStreams)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI]   VertexStream binding={} stride={} perInstance={} stepRate={}",
                Stream.Binding, Stream.Stride, Stream.bPerInstance, Stream.InstanceStepRate);
        }
        for (const FRHIVertexAttributeDesc& Attribute : Desc.VertexAttributes)
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI]   VertexAttribute element={} location={} binding={} format={} offset={}",
                static_cast<uint32_t>(Attribute.Element), Attribute.Location,
                Attribute.Binding, static_cast<uint32_t>(Attribute.Format), Attribute.Offset);
        }
        TELOS_LOG(LogCore, Error,
            "[RHI/NRI]   Native OM: depthCompare={}, depthWrite={}, stencilFrontCompare={}, "
            "stencilBackCompare={}, depthStencilFormat={}, colorCount={}.",
            static_cast<uint32_t>(OutputMerger.depth.compareOp),
            OutputMerger.depth.write,
            static_cast<uint32_t>(OutputMerger.stencil.front.compareOp),
            static_cast<uint32_t>(OutputMerger.stencil.back.compareOp),
            static_cast<uint32_t>(OutputMerger.depthStencilFormat),
            OutputMerger.colorNum);
        for (int32_t LayoutIndex = 0; LayoutIndex < Desc.ResourceLayouts.Num(); ++LayoutIndex)
        {
            const IRHIResourceLayout* ResourceLayout = Desc.ResourceLayouts[LayoutIndex];
            if (!ResourceLayout)
                continue;
            const FRHIResourceLayoutDesc& LayoutDesc = ResourceLayout->GetDesc();
            TELOS_LOG(LogCore, Error,
                "[RHI/NRI]   ResourceLayout space={} bindings={}.",
                LayoutDesc.RegisterSpace, LayoutDesc.Bindings.Num());
            for (const FRHIResourceBindingDesc& Binding : LayoutDesc.Bindings)
            {
                TELOS_LOG(LogCore, Error,
                    "[RHI/NRI]     Binding '{}' space={} register={} type={} stages={} arrayCount={} dynamicOffset={}.",
                    Binding.Name.CStr(), Binding.RegisterSpace, Binding.Binding,
                    static_cast<uint32_t>(Binding.Type), Binding.StageMask,
                    Binding.ArrayCount, Binding.bDynamicOffset);
            }
        }
        return {};
    }

    return TUniquePtr<IRHIGraphicsPipeline>(new FNRIGraphicsPipeline(*this, Pipeline, Desc, eastl::move(Layout)));
}

TUniquePtr<IRHIComputePipeline> FNRIDevice::CreateComputePipeline(const FRHIComputePipelineDesc& Desc)
{
    if (!Native || !Desc.IsValid())
        return {};
    auto* Shader = dynamic_cast<FNRIShaderModule*>(Desc.ComputeShader);
    if (!Shader || !Shader->IsValid())
        return {};
    TUniquePtr<FNRIPipelineLayout> Layout(new FNRIPipelineLayout(*this));
    if (!Layout->Initialize(Desc.ResourceLayouts))
        return {};

    const FRHIShaderModuleDesc& Source = Shader->GetDesc();
    nri::ComputePipelineDesc NativeDesc{};
    NativeDesc.pipelineLayout = Layout->GetNative();
    NativeDesc.shader.stage = nri::StageBits::COMPUTE_SHADER;
    NativeDesc.shader.bytecode = Source.Code;
    NativeDesc.shader.size = Source.CodeSize;
    NativeDesc.shader.entryPointName = Source.EntryPoint;
    NativeDesc.flags = nri::ComputePipelineBits::NONE;
    NativeDesc.robustness = nri::Robustness::DEFAULT;

    nri::Pipeline* Pipeline = nullptr;
    if (Core.CreateComputePipeline(*Native, NativeDesc, Pipeline) != nri::Result::SUCCESS || !Pipeline)
        return {};
    return TUniquePtr<IRHIComputePipeline>(new FNRIComputePipeline(*this, Pipeline, Desc, eastl::move(Layout)));
}

TUniquePtr<IRHIFramebuffer> FNRIDevice::CreateFramebuffer(const FRHIFramebufferDesc& Desc)
{
    if (!Native)
        return {};
    TUniquePtr<FNRIFramebuffer> Framebuffer(new FNRIFramebuffer(*this, Desc));
    if (!Framebuffer->IsValid())
        return {};
    return TUniquePtr<IRHIFramebuffer>(Framebuffer.Release());
}

TUniquePtr<IRHISurface> FNRIDevice::CreateSurface(const FRHISurfaceDesc& Desc)
{
    if (!Native || !Desc.IsValid())
        return {};
    return TUniquePtr<IRHISurface>(new FNRISurface(*this, Desc));
}

TUniquePtr<IRHISwapChain> FNRIDevice::CreateSwapChain(const FRHISwapChainDesc& Desc)
{
    auto* Surface = dynamic_cast<FNRISurface*>(Desc.Surface);
    if (!Native || !Desc.IsValid() || !Surface || Surface->GetDevice() != this)
        return {};
    TUniquePtr<FNRISwapChain> SwapChain(new FNRISwapChain(*this, Desc, *Surface));
    if (!SwapChain->Initialize())
        return {};
    return TUniquePtr<IRHISwapChain>(SwapChain.Release());
}

TUniquePtr<IRHICommandAllocator> FNRIDevice::CreateCommandAllocator(ERHICommandQueueType Type)
{
    if (!Native)
        return {};
    FNRIQueue* Queue = dynamic_cast<FNRIQueue*>(GetCommandQueue(Type));
    if (!Queue)
        return {};
    nri::CommandAllocator* Allocator = nullptr;
    if (Core.CreateCommandAllocator(*Queue->GetNative(), Allocator) != nri::Result::SUCCESS || !Allocator)
        return {};
    return TUniquePtr<IRHICommandAllocator>(new FNRICommandAllocator(*this, Allocator, Queue->GetNative(), Type));
}

TUniquePtr<IRHICommandList> FNRIDevice::CreateCommandList(ERHICommandQueueType Type, IRHICommandAllocator& Allocator)
{
    auto* NriAllocator = dynamic_cast<FNRICommandAllocator*>(&Allocator);
    if (!Native || !NriAllocator || NriAllocator->GetDevice() != this
        || NriAllocator->GetType() != Type)
        return {};
    nri::CommandBuffer* CommandBuffer = nullptr;
    if (Core.CreateCommandBuffer(*NriAllocator->GetNative(), CommandBuffer) != nri::Result::SUCCESS || !CommandBuffer)
        return {};

    nri::DescriptorPool* Pool = Type == ERHICommandQueueType::Copy ? nullptr : CreateCommandDescriptorPool();
    if (Type != ERHICommandQueueType::Copy && !Pool)
    {
        Core.DestroyCommandBuffer(CommandBuffer);
        return {};
    }
    return TUniquePtr<IRHICommandList>(
        new FNRICommandList(*this, CommandBuffer, *NriAllocator, Pool));
}

IRHICommandQueue* FNRIDevice::GetCommandQueue(ERHICommandQueueType Type)
{
    switch (Type)
    {
    case ERHICommandQueueType::Graphics: return GraphicsQueueWrapper.Get();
    case ERHICommandQueueType::Compute: return ComputeQueueWrapper.Get();
    case ERHICommandQueueType::Copy: return CopyQueueWrapper.Get();
    default: return nullptr;
    }
}

TUniquePtr<IRHIFence> FNRIDevice::CreateFence(uint64_t InitialValue)
{
    if (!Native)
        return {};
    nri::FenceDesc Desc{};
    Desc.initialValue = InitialValue;
    nri::Fence* Fence = nullptr;
    if (Core.CreateFence(*Native, Desc, Fence) != nri::Result::SUCCESS || !Fence)
        return {};
    return TUniquePtr<IRHIFence>(new FNRIFence(*this, Fence, true, ERHIFenceType::Timeline, InitialValue));
}

void FNRIDevice::WaitIdle()
{
    if (!Native)
        return;
    std::lock_guard<std::mutex> Lock(ApiMutex);
    if (Core.DeviceWaitIdle)
        Core.DeviceWaitIdle(Native);

    // Device idle is reserved for explicit global synchronization and teardown.
    // It is also the final drain for resources whose queue timeline could not be created.
    DestroyDeferredResourcesLocked();
}

FNRISwapChain::FNRISwapChain(FNRIDevice& InDevice, const FRHISwapChainDesc& InDesc,
    FNRISurface& InSurface)
    : Device(&InDevice), Desc(InDesc), Window(InSurface.GetDesc().Window)
{
}

FNRISwapChain::~FNRISwapChain()
{
    DestroyNative();
}

bool FNRISwapChain::Initialize()
{
    return CreateNative();
}

bool FNRISwapChain::CreateNative()
{
    if (!Device || !Device->IsInitialized() || !Device->GetCommandQueue(ERHICommandQueueType::Graphics))
        return false;

    auto* GraphicsQueue = static_cast<FNRIQueue*>(Device->GetCommandQueue(ERHICommandQueueType::Graphics));
    nri::SwapChainDesc NativeDesc{};
    NativeDesc.queue = GraphicsQueue->GetNative();
    NativeDesc.width = static_cast<nri::Dim_t>(Desc.Width);
    NativeDesc.height = static_cast<nri::Dim_t>(Desc.Height);
    // Vulkan implementations may require at least three presentable images.
    // Ask for that count up front instead of relying on a driver-side clamp.
    NativeDesc.textureNum = static_cast<uint8_t>(std::clamp(Desc.BufferCount, 3u, 8u));
    NativeDesc.format = nri::SwapChainFormat::BT709_G22_8BIT;
    // Non-VSync means an unpaced present. Explicit backends still require
    // ALLOW_TEARING to opt out of the compositor's refresh-bound present path.
    // NRI checks platform support and falls back to a supported present mode.
    NativeDesc.flags = Desc.bVSync
        ? nri::SwapChainBits::VSYNC
        : nri::SwapChainBits::ALLOW_TEARING;
    NativeDesc.queuedFrameNum = static_cast<uint8_t>(
        std::min(2u, NativeDesc.textureNum > 1 ? static_cast<uint32_t>(NativeDesc.textureNum) - 1u : 1u));

#if defined(_WIN32)
    if (Window.Kind != ENativeWindowKind::Win32)
        return false;
    NativeDesc.window.windows.hwnd = reinterpret_cast<void*>(Window.Window);
#elif defined(__linux__)
    if (Window.Kind == ENativeWindowKind::X11)
    {
        NativeDesc.window.x11.dpy = reinterpret_cast<void*>(Window.Display);
        NativeDesc.window.x11.window = static_cast<uint64_t>(Window.Window);
    }
    else if (Window.Kind == ENativeWindowKind::Wayland)
    {
        NativeDesc.window.wayland.display = reinterpret_cast<void*>(Window.Display);
        NativeDesc.window.wayland.surface = reinterpret_cast<void*>(Window.Window);
    }
    else
    {
        return false;
    }
#else
    return false;
#endif

    const nri::Result SwapChainResult =
        Device->GetSwapChainInterface().CreateSwapChain(*Device->GetNative(), NativeDesc, Native);
    if (SwapChainResult != nri::Result::SUCCESS || !Native)
    {
        TELOS_LOG(LogCore, Error, "[RHI] NRI swap-chain creation failed (result={}).",
            static_cast<uint32_t>(SwapChainResult));
        return false;
    }

    uint32_t TextureCount = 0;
    nri::Texture* const* NativeTextures =
        Device->GetSwapChainInterface().GetSwapChainTextures(*Native, TextureCount);
    if (!NativeTextures || TextureCount == 0)
    {
        TELOS_LOG(LogCore, Error, "[RHI] NRI swap chain returned no images (count={}).", TextureCount);
        DestroyNative();
        return false;
    }

    for (uint32_t Index = 0; Index < TextureCount; ++Index)
    {
        const nri::TextureDesc& NativeTextureDesc = Device->GetCore().GetTextureDesc(*NativeTextures[Index]);
        const ERHIFormat ActualColorFormat = FromNriFormat(NativeTextureDesc.format);
        if (ActualColorFormat == ERHIFormat::Unknown
            || (Index > 0 && ActualColorFormat != Desc.ColorFormat))
        {
            TELOS_LOG(LogCore, Error,
                "[RHI] NRI swap-chain image {} has unsupported/inconsistent format {} (expected {}).",
                Index, static_cast<uint32_t>(NativeTextureDesc.format),
                static_cast<uint32_t>(Desc.ColorFormat));
            DestroyNative();
            return false;
        }
        if (Index == 0)
            Desc.ColorFormat = ActualColorFormat;

        FRHITextureDesc TextureDesc{};
        TextureDesc.Width = NativeTextureDesc.width;
        TextureDesc.Height = NativeTextureDesc.height;
        TextureDesc.Depth = 1;
        TextureDesc.NumMips = 1;
        TextureDesc.ArrayLayers = 1;
        TextureDesc.SampleCount = 1;
        TextureDesc.Dimension = ERHITextureDimension::Texture2D;
        TextureDesc.Format = FromNriFormat(NativeTextureDesc.format);
        TextureDesc.UsageFlags = ERHITextureUsageFlags::RenderTarget;
        TextureDesc.DebugName = "NriSwapChainImage";

        TUniquePtr<FNRITexture> Texture(new FNRITexture(*Device, NativeTextures[Index], TextureDesc, false));
        FRHITextureViewDesc ViewDesc{};
        ViewDesc.Texture = Texture.Get();
        ViewDesc.Format = TextureDesc.Format;
        ViewDesc.MipLevelCount = 1;
        ViewDesc.ArrayLayerCount = 1;
        ViewDesc.DebugName = "NriSwapChainImageView";
        TUniquePtr<FNRITextureView> View(new FNRITextureView(*Device, *Texture, ViewDesc));
        if (!View->Initialize())
        {
            TELOS_LOG(LogCore, Error, "[RHI] Failed to create NRI swap-chain image view {}.", Index);
            DestroyNative();
            return false;
        }
        Images.Add(TUniquePtr<FNRITexture>(Texture.Release()));
        ImageViews.Add(TUniquePtr<FNRITextureView>(View.Release()));
    }

    AcquireSemaphores.Empty();
    ReleaseSemaphores.Empty();
    for (uint32_t Index = 0; Index < TextureCount; ++Index)
    {
        nri::FenceDesc SemaphoreDesc{};
        SemaphoreDesc.initialValue = nri::SWAPCHAIN_SEMAPHORE;
        nri::Fence* Acquire = nullptr;
        nri::Fence* Release = nullptr;
        if (Device->GetCore().CreateFence(*Device->GetNative(), SemaphoreDesc, Acquire) != nri::Result::SUCCESS
            || Device->GetCore().CreateFence(*Device->GetNative(), SemaphoreDesc, Release) != nri::Result::SUCCESS
            || !Acquire || !Release)
        {
            TELOS_LOG(LogCore, Error, "[RHI] Failed to create NRI swap-chain synchronization for image {}.", Index);
            if (Acquire) Device->GetCore().DestroyFence(Acquire);
            if (Release) Device->GetCore().DestroyFence(Release);
            DestroyNative();
            return false;
        }
        AcquireSemaphores.Add(TUniquePtr<FNRIFence>(new FNRIFence(
            *Device, Acquire, true, ERHIFenceType::Binary)));
        ReleaseSemaphores.Add(TUniquePtr<FNRIFence>(new FNRIFence(
            *Device, Release, true, ERHIFenceType::Binary)));
    }

    AcquireConsumptionFence = Device->CreateFence();
    if (!AcquireConsumptionFence.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[RHI] Failed to create NRI acquire-semaphore retirement fence.");
        DestroyNative();
        return false;
    }

    AcquireSemaphoreRetirementValues.SetNum(static_cast<int32_t>(TextureCount));
    AcquireConsumptionFenceValue = 0;
    CurrentAcquireSemaphoreIndex = 0;

    Desc.BufferCount = TextureCount;
    return true;
}

void FNRISwapChain::DestroyNative()
{
    if (Device && Native)
        Device->WaitIdle();
    ImageViews.Empty();
    // The image-view descriptors are deferred by FNRITextureView; retire them
    // before destroying the swap-chain textures they refer to.
    if (Device && Native)
        Device->WaitIdle();
    Images.Empty();
    AcquireSemaphores.Empty();
    ReleaseSemaphores.Empty();
    AcquireConsumptionFence.Reset();
    AcquireSemaphoreRetirementValues.Empty();
    AcquireConsumptionFenceValue = 0;
    CurrentAcquireSemaphoreIndex = 0;
    FrameIndex = 0;
    PresentId = 0;
    if (Device && Native)
        Device->GetSwapChainInterface().DestroySwapChain(Native);
    Native = nullptr;
    CurrentImageIndex = 0;
}

ERHIResult FNRISwapChain::Resize(uint32_t Width, uint32_t Height)
{
    if (!Device || Width == 0 || Height == 0)
        return ERHIResult::Failure;
    DestroyNative();
    Desc.Width = Width;
    Desc.Height = Height;
    return CreateNative() ? ERHIResult::Success : ERHIResult::OutOfDate;
}

ERHIResult FNRISwapChain::AcquireNextImage(IRHITextureView*& OutImage,
    IRHIFence*& OutAcquireFence, uint64_t TimeoutNanoseconds)
{
    OutImage = nullptr;
    OutAcquireFence = nullptr;
    if (!IsPresentable() || AcquireSemaphores.IsEmpty()
        || !AcquireConsumptionFence.IsValid())
    {
        return ERHIResult::SurfaceLost;
    }

    const bool bCaptureAcquireTiming = (FrameIndex % 120u) == 0u;
    const auto AcquireStart = bCaptureAcquireTiming
        ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const uint32_t SemaphoreIndex = static_cast<uint32_t>(FrameIndex % AcquireSemaphores.Num());
    const uint64_t RetirementValue =
        AcquireSemaphoreRetirementValues[static_cast<int32_t>(SemaphoreIndex)];
    const auto RetirementWaitStart = bCaptureAcquireTiming
        ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (RetirementValue > 0
        && AcquireConsumptionFence->GetCompletedValue() < RetirementValue)
    {
        const ERHIResult WaitResult =
            AcquireConsumptionFence->Wait(RetirementValue, TimeoutNanoseconds);
        if (!RHIIsSuccess(WaitResult))
            return WaitResult;
    }
    const auto RetirementWaitEnd = bCaptureAcquireTiming
        ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};

    FNRIFence* AcquireFence = AcquireSemaphores[static_cast<int32_t>(SemaphoreIndex)].Get();
    uint32_t ImageIndex = 0;
    const auto AcquireTextureStart = bCaptureAcquireTiming
        ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const nri::Result Result = Device->GetSwapChainInterface().AcquireNextTexture(
        *Native, *AcquireFence->GetNative(), ImageIndex);
    const auto AcquireTextureEnd = bCaptureAcquireTiming
        ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (Result != nri::Result::SUCCESS)
        return ToRHIResult(Result);
    if (ImageIndex >= static_cast<uint32_t>(ImageViews.Num()))
        return ERHIResult::Failure;

    CurrentAcquireSemaphoreIndex = SemaphoreIndex;
    CurrentImageIndex = ImageIndex;
    OutImage = ImageViews[static_cast<int32_t>(ImageIndex)].Get();
    OutAcquireFence = AcquireFence;
    if (bCaptureAcquireTiming)
    {
        const double RetirementWaitMs =
            std::chrono::duration<double, std::milli>(
                RetirementWaitEnd - RetirementWaitStart).count();
        const double AcquireTextureMs =
            std::chrono::duration<double, std::milli>(
                AcquireTextureEnd - AcquireTextureStart).count();
        const double TotalAcquireMs =
            std::chrono::duration<double, std::milli>(
                AcquireTextureEnd - AcquireStart).count();
        FDashboardRHIAcquireTelemetry Metrics;
        Metrics.Frame = FrameIndex + 1;
        Metrics.ImageIndex = ImageIndex;
        Metrics.SemaphoreRetirementWaitMilliseconds = RetirementWaitMs;
        Metrics.AcquireTextureMilliseconds = AcquireTextureMs;
        Metrics.TotalMilliseconds = TotalAcquireMs;
        FConsoleDashboard::Get().PublishRHIAcquireTelemetry(Metrics);
    }
    ++FrameIndex;
    return ERHIResult::Success;
}

ERHIResult FNRISwapChain::Present(const FRHIQueueFencePoint* Waits, uint32_t WaitCount)
{
    if (WaitCount > 0 && !Waits)
        return ERHIResult::Failure;
    if (!IsPresentable() || CurrentImageIndex >= static_cast<uint32_t>(ReleaseSemaphores.Num()))
        return ERHIResult::SurfaceLost;

    auto* Queue = static_cast<FNRIQueue*>(Device->GetCommandQueue(ERHICommandQueueType::Graphics));
    if (!Queue)
        return ERHIResult::Failure;

    for (uint32_t Index = 0; Index < WaitCount; ++Index)
    {
        auto* Fence = dynamic_cast<FNRIFence*>(Waits[Index].Fence);
        if (!Fence || Fence->GetDevice() != Device || !Fence->GetNative())
            return ERHIResult::Failure;
    }

    FNRIFence* ReleaseFence = ReleaseSemaphores[static_cast<int32_t>(CurrentImageIndex)].Get();
    const uint64_t RetirementValue = AcquireConsumptionFenceValue + 1;
    FRHIQueueSubmitDesc QueueSubmitDesc{};
    for (uint32_t Index = 0; Index < WaitCount; ++Index)
        QueueSubmitDesc.Waits.Add(Waits[Index]);
    QueueSubmitDesc.Signals.Add(FRHIQueueFencePoint{ ReleaseFence, 0 });
    QueueSubmitDesc.Signals.Add(FRHIQueueFencePoint{ AcquireConsumptionFence.Get(), RetirementValue });
    const uint64_t NextPresentId = PresentId + 1;
    const bool bCapturePresentTiming = ((NextPresentId - 1) % 120u) == 0u;
    using FPresentClock = std::chrono::steady_clock;
    const auto ReleaseSubmitStart = bCapturePresentTiming
        ? FPresentClock::now() : FPresentClock::time_point{};
    const ERHIResult SubmitResult = Queue->Submit(QueueSubmitDesc);
    const auto ReleaseSubmitEnd = bCapturePresentTiming
        ? FPresentClock::now() : FPresentClock::time_point{};
    if (!RHIIsSuccess(SubmitResult))
        return SubmitResult;

    AcquireConsumptionFenceValue = RetirementValue;
    AcquireSemaphoreRetirementValues[static_cast<int32_t>(CurrentAcquireSemaphoreIndex)] =
        RetirementValue;

    PresentId = NextPresentId;
    const auto QueuePresentStart = bCapturePresentTiming
        ? FPresentClock::now() : FPresentClock::time_point{};
    const nri::Result NativePresentResult = Device->GetSwapChainInterface().QueuePresent(
        *Native, *ReleaseFence->GetNative(), PresentId);
    const auto QueuePresentEnd = bCapturePresentTiming
        ? FPresentClock::now() : FPresentClock::time_point{};

    if (bCapturePresentTiming)
    {
        const double ReleaseSubmitMs = std::chrono::duration<double, std::milli>(
            ReleaseSubmitEnd - ReleaseSubmitStart).count();
        const double QueuePresentMs = std::chrono::duration<double, std::milli>(
            QueuePresentEnd - QueuePresentStart).count();
        FDashboardRHIPresentTelemetry Metrics;
        Metrics.PresentId = PresentId;
        Metrics.GraphicsAPI = static_cast<uint32_t>(Device->GetGraphicsAPI());
        Metrics.Result = static_cast<uint32_t>(NativePresentResult);
        Metrics.bVSync = Desc.bVSync;
        Metrics.bAllowTearing = !Desc.bVSync;
        Metrics.ReleaseSubmitMilliseconds = ReleaseSubmitMs;
        Metrics.QueuePresentMilliseconds = QueuePresentMs;
        FConsoleDashboard::Get().PublishRHIPresentTelemetry(Metrics);
    }
    return ToRHIResult(NativePresentResult);
}

bool FNRIBackend::SupportsAPI(ERHIGraphicsAPI API) const
{
    switch (API)
    {
    case ERHIGraphicsAPI::Default:
    case ERHIGraphicsAPI::Vulkan:
#if defined(_WIN32)
    case ERHIGraphicsAPI::Direct3D11:
    case ERHIGraphicsAPI::Direct3D12:
#endif
        return true;
    default:
        return false;
    }
}

TUniquePtr<IRHIDevice> FNRIBackend::CreateDevice()
{
    return TUniquePtr<IRHIDevice>(new FNRIDevice());
}
