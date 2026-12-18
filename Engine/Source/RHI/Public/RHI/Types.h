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

enum class ERHIRenderTargetKind : uint8_t
{
    Offscreen,
    Window
};

struct FRHIRenderTargetDesc
{
    ERHIRenderTargetKind Kind = ERHIRenderTargetKind::Offscreen;

    uint32_t Width = 0;
    uint32_t Height = 0;

    ERHIFormat ColorFormat = ERHIFormat::RGBA8Unorm;
    ERHIFormat DepthFormat = ERHIFormat::D24S8;

    // Only read when Kind == Window.
    FNativeWindowHandle Window;

    bool bVSync = true;
};

struct FRHIDeviceDesc
{
    ERHIGraphicsAPI GraphicsAPI = ERHIGraphicsAPI::Default;
    uint32_t AdapterIndex = 0;
    bool bEnableDebug = false;
    bool bVSync = true;
    bool bPreferHighPerformance = true;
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

    uint32_t MaxComputeBindings = 0;
    uint32_t MaxTextureDimension2D = 0;
    uint64_t MaxBufferSize = 0;
    uint32_t MaxColorAttachments = 1;
    uint32_t MaxVertexBindings = 1;
    uint32_t MaxVertexAttributes = 8;
    uint32_t MaxFramesInFlight = 1;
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
    uint32_t SupportedSampleCounts = 1u << 1;
};

enum class ERHITextureDimension : uint8_t
{
    Texture1D,
    Texture2D,
    Texture3D,
    TextureCube
};

enum class ERHITextureUsage : uint8_t
{
    ShaderResource,
    RenderTarget,
    DepthStencil,
    Storage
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
    // Usage is retained for the transitional immediate-mode backend. New backends
    // consume UsageFlags, which supports simultaneous sampled/render/storage/transfer use.
    ERHITextureUsage Usage = ERHITextureUsage::ShaderResource;
    ERHITextureUsageFlags UsageFlags = ERHITextureUsageFlags::ShaderResource;

    // Only used for backend debug labels; not retained by the RHI interface.
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return Width > 0 && Height > 0 && Depth > 0 && NumMips > 0
            && ArrayLayers > 0 && SampleCount > 0
            && Format != ERHIFormat::Unknown;
    }

    bool IsRenderTarget() const
    {
        return Usage == ERHITextureUsage::RenderTarget
            || Usage == ERHITextureUsage::DepthStencil
            || RHIHasFlag(UsageFlags, ERHITextureUsageFlags::RenderTarget)
            || RHIHasFlag(UsageFlags, ERHITextureUsageFlags::DepthStencil);
    }
};


// GPU buffer descriptions. Vertex layout is explicit and backend-neutral; the
// backend translates each element into its native vertex declaration.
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

// Transitional allocation category used by the legacy vertex/index/storage interfaces.
enum class ERHIBufferUsage : uint8_t
{
    Static,
    Storage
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
    SNorm16x4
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

struct FRHIBufferDesc
{
    uint32_t Size = 0;
    ERHIBufferUsage Usage = ERHIBufferUsage::Static;
    const char* DebugName = nullptr;
};

struct FRHIVertexBufferDesc : FRHIBufferDesc
{
    FRHIVertexLayout Layout;
};

struct FRHIIndexBufferDesc : FRHIBufferDesc
{
    bool b32BitIndices = false;
};

struct FRHIShaderProgramDesc
{
    // Compiled backend shader binaries. The bytecode format is selected by the
    // active RHI backend; source compilation belongs to the asset/shader pipeline.
    const void* VertexShaderData = nullptr;
    uint32_t VertexShaderSize = 0;
    const void* FragmentShaderData = nullptr;
    uint32_t FragmentShaderSize = 0;
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return VertexShaderData && VertexShaderSize > 0
            && FragmentShaderData && FragmentShaderSize > 0;
    }
};

struct FRHIComputeShaderProgramDesc
{
    const void* ComputeShaderData = nullptr;
    uint32_t ComputeShaderSize = 0;
    const char* DebugName = nullptr;
    uint32_t ThreadGroupSize[3] = { 1, 1, 1 };

    bool IsValid() const
    {
        return ComputeShaderData && ComputeShaderSize > 0;
    }
};

enum class ERHIAccess : uint8_t
{
    Read,
    Write,
    ReadWrite
};

// Storage buffers are byte-addressable resources exposed to compute shaders.
// Access describes the shader-side permissions requested at allocation time.
struct FRHIStorageBufferDesc : FRHIBufferDesc
{
    ERHIAccess Access = ERHIAccess::ReadWrite;

    bool IsValid() const
    {
        return Usage == ERHIBufferUsage::Storage && Size >= sizeof(uint32_t)
            && (Size % sizeof(uint32_t)) == 0;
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
    // The first five members preserve the old immediate-pass defaults.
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

    // Empty preserves the legacy bBlendEnabled behavior for one color target.
    // Otherwise one state is supplied for each color attachment.
    TArray<FRHIBlendAttachmentState> ColorBlendStates;
};

enum class ERHIUniformType : uint8_t
{
    Sampler,
    Vec4,
    // Matrix data follows the engine's row-major, row-vector convention. Backends
    // convert it to their native shader matrix layout when submitting uniforms.
    Mat3,
    Mat4
};

struct FRHIUniformDesc
{
    const char* Name = nullptr;
    ERHIUniformType Type = ERHIUniformType::Sampler;
    uint16_t Count = 1;

    bool IsValid() const { return Name && Name[0] != '\0' && Count > 0; }
};


// Intermediate shader representation passed from the engine shader-language
// compiler to the active RHI backend. Backend output remains opaque to callers.
enum class ERHIShaderStage : uint8_t
{
    Vertex,
    Fragment,
    Compute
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

// Representation emitted by the shader-language compiler for the active backend.
// Source forms (GLSL/HLSL/MSL/WGSL) still require a backend-side compiler step;
// bytecode forms (SPIRV/DXBC/DXIL) are final and are only wrapped by the backend.
enum class ERHIShaderSourceLanguage : uint8_t
{
    GLSL,
    SPIRV,
    HLSL,
    MSL,
    WGSL,
    DXBC,
    DXIL
};

inline bool IsRHIShaderBytecode(ERHIShaderSourceLanguage Language)
{
    return Language == ERHIShaderSourceLanguage::SPIRV
        || Language == ERHIShaderSourceLanguage::DXBC
        || Language == ERHIShaderSourceLanguage::DXIL;
}

enum class ERHIShaderMatrixLayout : uint8_t
{
    RowMajor,
    ColumnMajor
};

enum class ERHIShaderScalarType : uint8_t
{
    Unknown,
    Bool,
    Int,
    UInt,
    Float,
    Double
};

struct FRHIShaderVarying
{
    FString Name;
    FString Semantic;
    uint32_t SemanticIndex = 0;
    uint32_t Location = 0;
    ERHIShaderScalarType ScalarType = ERHIShaderScalarType::Unknown;
    uint8_t ComponentCount = 0;
    bool bSystemValue = false;
};

struct FRHIShaderStageInterface
{
    TArray<FRHIShaderVarying> Inputs;
    TArray<FRHIShaderVarying> Outputs;
};

enum class ERHIShaderParameterKind : uint8_t
{
    Uniform,
    UniformBuffer,
    Texture,
    Sampler,
    StorageTexture,
    StorageBuffer
};

enum class ERHIShaderParameterValueType : uint8_t
{
    Scalar,
    Vector,
    Matrix,
    Texture,
    Sampler,
    Storage,
    Unknown
};

enum class ERHIShaderParameterAccess : uint8_t
{
    None,
    ReadOnly,
    WriteOnly,
    ReadWrite
};

// Shape of a reflected texture or buffer resource.
enum class ERHIShaderResourceDimension : uint8_t
{
    Unknown,
    Texture1D,
    Texture2D,
    Texture2DArray,
    Texture2DMS,
    Texture2DMSArray,
    Texture3D,
    TextureCube,
    TextureCubeArray,
    TypedBuffer,
    StructuredBuffer,
    ByteAddressBuffer
};

// Backend-neutral reflected parameter metadata. Names are the user-visible
// authoring names from Slang reflection; backends normalize their generated
// source/bindings to these names.
struct FRHIShaderParameter
{
    FString Name;
    FString TypeName;
    ERHIShaderParameterKind Kind = ERHIShaderParameterKind::Uniform;
    ERHIShaderParameterValueType ValueType = ERHIShaderParameterValueType::Unknown;
    ERHIShaderScalarType ScalarType = ERHIShaderScalarType::Unknown;
    uint8_t ComponentCount = 1;
    uint8_t RowCount = 1;
    uint8_t ColumnCount = 1;
    uint16_t ArrayCount = 1;
    uint32_t Offset = 0;
    uint32_t Size = 0;
    // Binding index exactly as emitted for the compile target (including any
    // backend binding shifts requested through FRHIShaderBindingLayout).
    uint32_t BindingIndex = 0;
    // Backend-neutral resource slot (BindingIndex minus the layout shift). This
    // is the value renderers pass to BindTexture/BindStorageBuffer.
    uint32_t BindingSlot = 0;
    ERHIShaderParameterAccess Access = ERHIShaderParameterAccess::None;
    ERHIShaderResourceDimension Dimension = ERHIShaderResourceDimension::Unknown;
    uint8_t StageMask = 0;
    bool bUsed = false;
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

// The active RHI backend selects a generic shader representation that its
// compilation pipeline accepts. The shader-language module translates this
// request into the corresponding Slang target; no backend types are exposed.
// Resource binding model required by the active backend. Shader authors write
// HLSL-style registers (b#, t#, s#, u#) or let Slang assign them; descriptor-based
// targets then add these shifts so register N lands on the binding the backend
// expects. A reflected BindingSlot is always the unshifted register number.
struct FRHIShaderBindingLayout
{
    // Binding of the stage's single uniform block, indexed by ERHIShaderStage.
    uint32_t UniformBufferBinding[3] = { 0, 0, 0 };
    uint32_t TextureBindingShift = 0;
    uint32_t SamplerBindingShift = 0;
    uint32_t StorageBindingShift = 0;
    uint32_t DescriptorSet = 0;
};

struct FRHIShaderCompilerOptions
{
    ERHIShaderSourceLanguage SourceLanguage = ERHIShaderSourceLanguage::GLSL;
    ERHIShaderMatrixLayout MatrixLayout = ERHIShaderMatrixLayout::ColumnMajor;
    FString Profile = "glsl_450";
    FRHIShaderBindingLayout BindingLayout;

    bool IsValid() const
    {
        return !Profile.IsEmpty();
    }
};

struct FRHIShaderCompileDesc
{
    // Compiler output: intermediate source text, or final bytecode when
    // IsRHIShaderBytecode(SourceLanguage).
    FString SourcePath;
    FString WorkingDirectory;
    FString EntryPoint;
    ERHIShaderStage Stage = ERHIShaderStage::Vertex;
    ERHIShaderSourceLanguage SourceLanguage = ERHIShaderSourceLanguage::GLSL;
    FRHIShaderStageInterface Interface;
    // Reflected parameters visible to this stage only.
    TArray<FRHIShaderParameter> Parameters;
    // Varyings crossing the vertex->fragment boundary (the fragment stage's
    // non-system inputs). Identical for both stages of a program, so a backend
    // can derive matching linkage keys while compiling each stage separately.
    TArray<FRHIShaderVarying> StageLinkage;
};
