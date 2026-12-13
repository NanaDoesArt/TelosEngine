#pragma once

#include "RHIAPI.h"
#include "HAL/NativeWindowHandle.h"

#include <cstdint>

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
    bool bEnableDebug = false;
    bool bVSync = true;
};

enum class ERHITextureUsage : uint8_t
{
    ShaderResource,
    RenderTarget,
    DepthStencil
};

// Backend-neutral texture description. A backend owns the real allocation; the RHI
// interface only exposes this description and validity.
struct FRHITextureDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t Depth = 1;
    uint32_t NumMips = 1;

    ERHIFormat Format = ERHIFormat::RGBA8Unorm;
    ERHITextureUsage Usage = ERHITextureUsage::ShaderResource;

    // Only used for backend debug labels; not retained by the RHI interface.
    const char* DebugName = nullptr;

    bool IsValid() const
    {
        return Width > 0 && Height > 0 && Depth > 0 && NumMips > 0
            && Format != ERHIFormat::Unknown;
    }

    bool IsRenderTarget() const
    {
        return Usage == ERHITextureUsage::RenderTarget
            || Usage == ERHITextureUsage::DepthStencil;
    }
};
