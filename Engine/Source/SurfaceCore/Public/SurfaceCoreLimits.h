#pragma once

#include <cstdint>

// Surface texture resources use RGBA8 pixels and are bounded before CPU copies
// or GPU allocations are attempted.
inline constexpr uint64_t SurfaceMaxTextureDataBytes = 64ull * 1024ull * 1024ull;
