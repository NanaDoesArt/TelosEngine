#pragma once

#include <cstdint>

// Texture sampling is chosen by the resource source. Antialiased glyph atlases
// use Linear; pixel-art and bitmap-font atlases can request Nearest.
enum class ESurfaceTextureSampling : uint8_t
{
    Linear,
    Nearest
};
