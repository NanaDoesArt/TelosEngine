#pragma once

#include <cstdint>

// Backend-neutral texture format. Named after the data layout rather than any one API,
// so RHI backends map it to their own enum.
enum class EPixelFormat : uint8_t
{
    Unknown,
    BGRA8,
    RGBA8,
    RGBA8Srgb,
    RGBA16Float,
    RGBA32Float,
    D24S8,
    D32Float
};

constexpr bool IsDepthStencilFormat(EPixelFormat Format)
{
    return Format == EPixelFormat::D24S8 || Format == EPixelFormat::D32Float;
}
