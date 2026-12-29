#pragma once

#include "RHIAPI.h"
#include "HAL/NativeWindowHandle.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "TypeRegistration.h"

#include <cstdint>

// Graphics API requested by the engine. Default lets the active RHI implementation
// resolve the best supported API for the current platform.
RENUM()
enum class ERHIGraphicsAPI : uint8_t
{
    Default,
    Vulkan,
    Direct3D11,
    Direct3D12,
    Metal,
    OpenGL,
    OpenGLES
};

// ==============================================================================
// Backend-neutral RHI descriptions.
//
// These types are plain data. A backend translates them into its own vocabulary;
// no public header outside the RHI module may include a backend header.
// ==============================================================================

enum class ERHIFormat : uint8_t
{
    Unknown,
    BGRA8Unorm,
    RGBA8Unorm,
    RGBA8Srgb,
    RGBA16Float,
    RGBA32Float,
    D24S8,
    D32Float
};

enum class ERHIResolveMode : uint8_t
{
    Average,
    Minimum,
    Maximum,
    SampleZero
};

enum class ERHIFenceType : uint8_t
{
    Timeline,
    Binary
};

enum class ERHIVendor : uint8_t
{
    Unknown,
    Nvidia,
    AMD,
    Intel
};


enum class ERHIShaderBinaryFormat : uint8_t
{
    Unknown,
    SPIRV,
    DXBC,
    DXIL,
    GLSL,
    GLSLES,
    MSL,
    MetalLibrary,
    WGSL
};
// Linear color used for clear operations. Kept as floats so callers do not have to
// know a backend's packed-channel convention.
struct FRHIColor
{
    float R = 0.0f;
    float G = 0.0f;
    float B = 0.0f;
    float A = 1.0f;

    constexpr FRHIColor() = default;
    constexpr FRHIColor(float InR, float InG, float InB, float InA = 1.0f)
        : R(InR), G(InG), B(InB), A(InA)
    {
    }
};

// Pixel-space rectangle. The RHI does not use window coordinates.
struct FRHIRect
{
    int32_t X = 0;
    int32_t Y = 0;
    uint32_t Width = 0;
    uint32_t Height = 0;

    constexpr FRHIRect() = default;
    constexpr FRHIRect(int32_t InX, int32_t InY, uint32_t InWidth, uint32_t InHeight)
        : X(InX), Y(InY), Width(InWidth), Height(InHeight)
    {
    }

    bool IsEmpty() const { return Width == 0 || Height == 0; }
};

struct FRHIDeviceDesc
{
    ERHIGraphicsAPI GraphicsAPI = ERHIGraphicsAPI::Default;
    uint32_t AdapterIndex = 0;
    bool bEnableDebug = false;
    bool bVSync = false;
    bool bPreferHighPerformance = true;
};

struct FRHIAdapterInfo
{
    bool bIsKnown = false;
    FString Name;
    ERHIVendor Vendor = ERHIVendor::Unknown;
    uint32_t DeviceID = 0;
    uint32_t DriverVersion = 0;
    uint64_t DedicatedVideoMemory = 0;
    uint64_t SharedSystemMemory = 0;
    uint64_t UIDHigh = 0;
    uint64_t UIDLow = 0;
};

// Capabilities are unknown until the backend has completed native device
// initialization. A false feature bit is meaningful only when bIsKnown is true.
struct FRHIDeviceCapabilities
{
    bool bIsKnown = false;

    // Programmable pipeline and execution features.
    bool bComputeShaders = false;
    bool bGeometryShaders = false;
    bool bTessellationShaders = false;
    bool bIndirectDraw = false;
    bool bInstancing = false;
    bool bMultiDrawIndirect = false;

    // Resource model features. A false value is a capability result, not a
    // promise that the backend will silently emulate the feature.
    bool bUniformBuffers = false;
    bool bStorageBuffers = false;
    bool bStorageTextures = false;
    bool bTextureArrays = false;
    bool bTexture3D = false;
    bool bSamplerObjects = false;
    bool bIndependentBlend = false;
    bool bTimelineFences = false;
    bool bRayTracing = false;

    // Queue availability. Backends may alias queue types when the native API
    // does not expose physically distinct queues.
    bool bGraphicsQueue = false;
    bool bComputeQueue = false;
    bool bCopyQueue = false;
    bool bGraphicsComputeQueueAliased = false;
    bool bGraphicsCopyQueueAliased = false;
    bool bComputeCopyQueueAliased = false;

    uint32_t MaxComputeBindings = 0;
    uint32_t MaxUniformBufferBindings = 0;
    uint32_t MaxStorageBufferBindings = 0;
    uint32_t MaxStorageTextureBindings = 0;
    uint32_t MaxSamplerBindings = 0;
    uint32_t MaxTextureDimension2D = 0;
    uint32_t MaxTextureDimension3D = 0;
    uint32_t MaxTextureArrayLayers = 0;
    uint64_t MaxBufferSize = 0;
    uint32_t MaxColorAttachments = 1;
    uint32_t MaxVertexBindings = 1;
    uint32_t MaxVertexAttributes = 8;
    uint32_t TextureTransferRowPitchAlignment = 1;
    uint32_t TextureTransferSlicePitchAlignment = 1;
    // Byte alignment required for offsets into constant-buffer views.
    uint32_t ConstantBufferOffsetAlignment = 1;
    // Bit N is set when an attachment sample count of N is supported.
    uint32_t SupportedSampleCounts = 1u << 1;
};

struct FRHIFormatCapabilities
{
    bool bIsKnown = false;
    bool bSampled = false;
    bool bFilterable = false;
    bool bRenderTarget = false;
    bool bDepthStencil = false;
    bool bStorage = false;
    bool bBlendable = false;
    bool bResolve = false;
    uint32_t SupportedSampleCounts = 1u << 1;
    // Bit N is set when ERHIResolveMode N is supported for this format.
    uint32_t SupportedResolveModes = 0;
};

enum class ERHITextureDimension : uint8_t
{
    Texture1D,
    Texture2D,
    Texture3D,
    TextureCube
};

enum class ERHITextureUsageFlags : uint32_t
{
    None = 0,
    ShaderResource = 1u << 0,
    RenderTarget = 1u << 1,
    DepthStencil = 1u << 2,
    Storage = 1u << 3,
    TransferSource = 1u << 4,
    TransferDestination = 1u << 5
};

constexpr ERHITextureUsageFlags operator|(ERHITextureUsageFlags A, ERHITextureUsageFlags B)
{
    return static_cast<ERHITextureUsageFlags>(
        static_cast<uint32_t>(A) | static_cast<uint32_t>(B));
}

constexpr ERHITextureUsageFlags operator&(ERHITextureUsageFlags A, ERHITextureUsageFlags B)
{
    return static_cast<ERHITextureUsageFlags>(
        static_cast<uint32_t>(A) & static_cast<uint32_t>(B));
}

constexpr bool RHIHasFlag(ERHITextureUsageFlags Value, ERHITextureUsageFlags Flag)
{
    return (Value & Flag) != ERHITextureUsageFlags::None;
}

// Backend-neutral texture description. A backend owns the real allocation; the RHI
// interface only exposes this description and validity.
struct FRHITextureDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t Depth = 1;
    uint32_t NumMips = 1;
    uint32_t ArrayLayers = 1;
    uint8_t SampleCount = 1;

    ERHITextureDimension Dimension = ERHITextureDimension::Texture2D;
    ERHIFormat Format = ERHIFormat::RGBA8Unorm;
    ERHITextureUsageFlags UsageFlags = ERHITextureUsageFlags::ShaderResource;

    // Only used for backend debug labels; not retained by the RHI interface.
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        if (Width == 0 || Height == 0 || Depth == 0 || NumMips == 0
            || ArrayLayers == 0 || SampleCount == 0 || Format == ERHIFormat::Unknown
            || UsageFlags == ERHITextureUsageFlags::None)
            return false;

        switch (Dimension)
        {
        case ERHITextureDimension::Texture1D:
            if (Height != 1 || Depth != 1) return false;
            break;
        case ERHITextureDimension::Texture2D:
            if (Depth != 1) return false;
            break;
        case ERHITextureDimension::Texture3D:
            if (ArrayLayers != 1) return false;
            break;
        case ERHITextureDimension::TextureCube:
            if (Depth != 1 || Width != Height || ArrayLayers % 6 != 0) return false;
            break;
        default:
            return false;
        }

        // Multisampled images are 2D render targets and cannot have mip chains.
        return SampleCount == 1 || (Dimension == ERHITextureDimension::Texture2D && NumMips == 1);
    }

    bool IsRenderTarget() const
    {
        return RHIHasFlag(UsageFlags, ERHITextureUsageFlags::RenderTarget)
            || RHIHasFlag(UsageFlags, ERHITextureUsageFlags::DepthStencil);
    }
};


enum class ERHICullMode : uint8_t
{
    None,
    Clockwise,
    CounterClockwise
};

enum class ERHIDepthCompare : uint8_t
{
    Always,
    Less,
    LessEqual,
    Equal,
    GreaterEqual,
    Greater,
    NotEqual,
    Never
};

enum class ERHIFrontFace : uint8_t
{
    Clockwise,
    CounterClockwise
};

enum class ERHIPolygonMode : uint8_t
{
    Fill,
    Line,
    Point
};

enum class ERHIStencilOperation : uint8_t
{
    Keep,
    Zero,
    Replace,
    IncrementClamp,
    DecrementClamp,
    Invert,
    IncrementWrap,
    DecrementWrap
};

enum class ERHIBlendFactor : uint8_t
{
    Zero,
    One,
    SourceColor,
    OneMinusSourceColor,
    DestinationColor,
    OneMinusDestinationColor,
    SourceAlpha,
    OneMinusSourceAlpha,
    DestinationAlpha,
    OneMinusDestinationAlpha,
    ConstantColor,
    OneMinusConstantColor,
    ConstantAlpha,
    OneMinusConstantAlpha
};

enum class ERHIBlendOperation : uint8_t
{
    Add,
    Subtract,
    ReverseSubtract,
    Minimum,
    Maximum
};

enum class ERHIColorWriteMask : uint8_t
{
    None = 0,
    Red = 1u << 0,
    Green = 1u << 1,
    Blue = 1u << 2,
    Alpha = 1u << 3,
    All = 0x0F
};

constexpr ERHIColorWriteMask operator|(ERHIColorWriteMask A, ERHIColorWriteMask B)
{
    return static_cast<ERHIColorWriteMask>(
        static_cast<uint8_t>(A) | static_cast<uint8_t>(B));
}

constexpr bool RHIHasFlag(ERHIColorWriteMask Value, ERHIColorWriteMask Flag)
{
    return (static_cast<uint8_t>(Value) & static_cast<uint8_t>(Flag))
        == static_cast<uint8_t>(Flag);
}

struct FRHIBlendAttachmentState
{
    bool bEnabled = false;
    ERHIBlendFactor SourceColor = ERHIBlendFactor::One;
    ERHIBlendFactor DestinationColor = ERHIBlendFactor::Zero;
    ERHIBlendOperation ColorOperation = ERHIBlendOperation::Add;
    ERHIBlendFactor SourceAlpha = ERHIBlendFactor::One;
    ERHIBlendFactor DestinationAlpha = ERHIBlendFactor::Zero;
    ERHIBlendOperation AlphaOperation = ERHIBlendOperation::Add;
    ERHIColorWriteMask WriteMask = ERHIColorWriteMask::All;
};

struct FRHIStencilFaceState
{
    ERHIDepthCompare Compare = ERHIDepthCompare::Always;
    ERHIStencilOperation StencilFail = ERHIStencilOperation::Keep;
    ERHIStencilOperation DepthFail = ERHIStencilOperation::Keep;
    ERHIStencilOperation Pass = ERHIStencilOperation::Keep;
};

struct FRHIPipelineState
{
    ERHICullMode CullMode = ERHICullMode::CounterClockwise;
    ERHIDepthCompare DepthCompare = ERHIDepthCompare::LessEqual;
    bool bDepthTest = true;
    bool bDepthWrite = true;
    bool bBlendEnabled = false;

    ERHIFrontFace FrontFace = ERHIFrontFace::CounterClockwise;
    ERHIPolygonMode PolygonMode = ERHIPolygonMode::Fill;
    bool bDepthClampEnabled = false;
    bool bDepthBiasEnabled = false;
    float DepthBiasConstant = 0.0f;
    float DepthBiasSlope = 0.0f;
    float DepthBiasClamp = 0.0f;

    bool bStencilTest = false;
    uint8_t StencilReadMask = 0xFF;
    uint8_t StencilWriteMask = 0xFF;
    FRHIStencilFaceState FrontStencil;
    FRHIStencilFaceState BackStencil;

    bool bAlphaToCoverage = false;
    uint8_t SampleCount = 1;

    // One state is supplied for each color attachment when the array is non-empty.
    TArray<FRHIBlendAttachmentState> ColorBlendStates;
};

// Shader-stage identifiers used by shader module creation.
enum class ERHIShaderStage : uint8_t
{
    Vertex,
    Fragment,
    Compute
};

inline uint8_t RHIShaderStageBit(ERHIShaderStage Stage)
{
    switch (Stage)
    {
    case ERHIShaderStage::Vertex: return 1u << 0;
    case ERHIShaderStage::Fragment: return 1u << 1;
    case ERHIShaderStage::Compute: return 1u << 2;
    default: return 0;
    }
}

