#pragma once

#include "RenderCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"

#include <cstdint>

// Backend-neutral resource descriptions and render state. RenderCore consumers
// (Engine, Renderer, Surface) use these types; RenderCore translates them to
// the active RHI backend's native vocabulary inside its implementation.

enum class ERenderVertexElement : uint8_t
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

enum class ERenderVertexFormat : uint8_t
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
    // Additional compact formats for half-float UVs and normalized packed data.
    Float16x2,
    Float16x3,
    Float16x4,
    UNorm16x2,
    UNorm16x4,
    SNorm8x4
};

struct FRenderVertexAttribute
{
    ERenderVertexElement Element = ERenderVertexElement::Position;
    ERenderVertexFormat Format = ERenderVertexFormat::Float3;
    uint16_t Offset = 0;
};

struct FRenderVertexLayout
{
    static constexpr uint8_t MaxAttributes = 8;
    FRenderVertexAttribute Attributes[MaxAttributes]{};
    uint8_t AttributeCount = 0;
    uint16_t Stride = 0;

    bool IsValid() const
    {
        return Stride > 0 && AttributeCount > 0 && AttributeCount <= MaxAttributes;
    }
};

struct FRenderVertexBufferDesc
{
    FString DebugName;
    uint32_t Size = 0;
    FRenderVertexLayout Layout;

    bool IsValid() const
    {
        return Size > 0 && Layout.IsValid();
    }
};

struct FRenderIndexBufferDesc
{
    FString DebugName;
    uint32_t Size = 0;
    bool b32BitIndices = false;

    bool IsValid() const
    {
        const uint32_t IndexStride = b32BitIndices ? 4u : 2u;
        return Size > 0 && (Size % IndexStride) == 0;
    }
};

enum class ERenderCullMode : uint8_t
{
    None,
    Clockwise,
    CounterClockwise
};

enum class ERenderDepthCompare : uint8_t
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

enum class ERenderFrontFace : uint8_t
{
    Clockwise,
    CounterClockwise
};

enum class ERenderPolygonMode : uint8_t
{
    Fill,
    Line,
    Point
};

enum class ERenderStencilOperation : uint8_t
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

enum class ERenderBlendFactor : uint8_t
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

enum class ERenderBlendOperation : uint8_t
{
    Add,
    Subtract,
    ReverseSubtract,
    Minimum,
    Maximum
};

enum class ERenderColorWriteMask : uint8_t
{
    None = 0,
    Red = 1u << 0,
    Green = 1u << 1,
    Blue = 1u << 2,
    Alpha = 1u << 3,
    All = 0x0F
};

constexpr ERenderColorWriteMask operator|(ERenderColorWriteMask A, ERenderColorWriteMask B)
{
    return static_cast<ERenderColorWriteMask>(
        static_cast<uint8_t>(A) | static_cast<uint8_t>(B));
}

constexpr bool RenderHasFlag(ERenderColorWriteMask Value, ERenderColorWriteMask Flag)
{
    return (static_cast<uint8_t>(Value) & static_cast<uint8_t>(Flag))
        == static_cast<uint8_t>(Flag);
}

struct FRenderBlendAttachmentState
{
    bool bEnabled = false;
    ERenderBlendFactor SourceColor = ERenderBlendFactor::One;
    ERenderBlendFactor DestinationColor = ERenderBlendFactor::Zero;
    ERenderBlendOperation ColorOperation = ERenderBlendOperation::Add;
    ERenderBlendFactor SourceAlpha = ERenderBlendFactor::One;
    ERenderBlendFactor DestinationAlpha = ERenderBlendFactor::Zero;
    ERenderBlendOperation AlphaOperation = ERenderBlendOperation::Add;
    ERenderColorWriteMask WriteMask = ERenderColorWriteMask::All;
};

struct FRenderStencilFaceState
{
    ERenderDepthCompare Compare = ERenderDepthCompare::Always;
    ERenderStencilOperation StencilFail = ERenderStencilOperation::Keep;
    ERenderStencilOperation DepthFail = ERenderStencilOperation::Keep;
    ERenderStencilOperation Pass = ERenderStencilOperation::Keep;
};

struct FRenderPipelineState
{
    ERenderCullMode CullMode = ERenderCullMode::CounterClockwise;
    ERenderDepthCompare DepthCompare = ERenderDepthCompare::LessEqual;
    bool bDepthTest = true;
    bool bDepthWrite = true;
    bool bBlendEnabled = false;

    ERenderFrontFace FrontFace = ERenderFrontFace::CounterClockwise;
    ERenderPolygonMode PolygonMode = ERenderPolygonMode::Fill;
    bool bDepthClampEnabled = false;
    bool bDepthBiasEnabled = false;
    float DepthBiasConstant = 0.0f;
    float DepthBiasSlope = 0.0f;
    float DepthBiasClamp = 0.0f;

    bool bStencilTest = false;
    uint8_t StencilReadMask = 0xFF;
    uint8_t StencilWriteMask = 0xFF;
    FRenderStencilFaceState FrontStencil;
    FRenderStencilFaceState BackStencil;

    bool bAlphaToCoverage = false;
    uint8_t SampleCount = 1;

    // One state is supplied for each color attachment when the array is non-empty.
    TArray<FRenderBlendAttachmentState> ColorBlendStates;

    // Restores defaults without discarding attachment-state capacity.
    void Reset()
    {
        CullMode = ERenderCullMode::CounterClockwise;
        DepthCompare = ERenderDepthCompare::LessEqual;
        bDepthTest = true;
        bDepthWrite = true;
        bBlendEnabled = false;
        FrontFace = ERenderFrontFace::CounterClockwise;
        PolygonMode = ERenderPolygonMode::Fill;
        bDepthClampEnabled = false;
        bDepthBiasEnabled = false;
        DepthBiasConstant = 0.0f;
        DepthBiasSlope = 0.0f;
        DepthBiasClamp = 0.0f;
        bStencilTest = false;
        StencilReadMask = 0xFF;
        StencilWriteMask = 0xFF;
        FrontStencil = FRenderStencilFaceState();
        BackStencil = FRenderStencilFaceState();
        bAlphaToCoverage = false;
        SampleCount = 1;
        ColorBlendStates.Empty();
    }
};

inline bool operator==(const FRenderVertexAttribute& A, const FRenderVertexAttribute& B)
{
    return A.Element == B.Element && A.Format == B.Format && A.Offset == B.Offset;
}

inline bool operator!=(const FRenderVertexAttribute& A, const FRenderVertexAttribute& B)
{
    return !(A == B);
}

inline bool operator==(const FRenderVertexLayout& A, const FRenderVertexLayout& B)
{
    if (A.Stride != B.Stride || A.AttributeCount != B.AttributeCount)
        return false;
    for (uint8_t Index = 0; Index < A.AttributeCount; ++Index)
    {
        if (A.Attributes[Index] != B.Attributes[Index])
            return false;
    }
    return true;
}

inline bool operator!=(const FRenderVertexLayout& A, const FRenderVertexLayout& B)
{
    return !(A == B);
}

inline bool operator==(const FRenderBlendAttachmentState& A, const FRenderBlendAttachmentState& B)
{
    return A.bEnabled == B.bEnabled
        && A.SourceColor == B.SourceColor
        && A.DestinationColor == B.DestinationColor
        && A.ColorOperation == B.ColorOperation
        && A.SourceAlpha == B.SourceAlpha
        && A.DestinationAlpha == B.DestinationAlpha
        && A.AlphaOperation == B.AlphaOperation
        && A.WriteMask == B.WriteMask;
}

inline bool operator!=(const FRenderBlendAttachmentState& A, const FRenderBlendAttachmentState& B)
{
    return !(A == B);
}

inline bool operator==(const FRenderStencilFaceState& A, const FRenderStencilFaceState& B)
{
    return A.Compare == B.Compare
        && A.StencilFail == B.StencilFail
        && A.DepthFail == B.DepthFail
        && A.Pass == B.Pass;
}

inline bool operator!=(const FRenderStencilFaceState& A, const FRenderStencilFaceState& B)
{
    return !(A == B);
}

inline bool operator==(const FRenderPipelineState& A, const FRenderPipelineState& B)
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
        || A.FrontStencil != B.FrontStencil
        || A.BackStencil != B.BackStencil
        || A.bAlphaToCoverage != B.bAlphaToCoverage
        || A.SampleCount != B.SampleCount
        || A.ColorBlendStates.Num() != B.ColorBlendStates.Num())
    {
        return false;
    }

    for (int32_t Index = 0; Index < A.ColorBlendStates.Num(); ++Index)
    {
        if (A.ColorBlendStates[Index] != B.ColorBlendStates[Index])
            return false;
    }
    return true;
}

inline bool operator!=(const FRenderPipelineState& A, const FRenderPipelineState& B)
{
    return !(A == B);
}
