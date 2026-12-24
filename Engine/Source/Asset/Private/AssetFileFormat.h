#pragma once

#include <cstdint>

namespace AssetFileFormat
{
    inline constexpr uint32_t AssetTag = 0x54535341u;   // "ASST" in little-endian byte order.
    inline constexpr uint32_t MinimumSupportedAssetVersion = 2u;
    inline constexpr uint32_t AssetVersion = 3u;

    inline constexpr bool IsSupportedAssetVersion(uint32_t Version)
    {
        return Version >= MinimumSupportedAssetVersion && Version <= AssetVersion;
    }
    inline constexpr uint32_t PackageTag = 0x4B505454u; // "TTPK" in little-endian byte order.
    inline constexpr uint32_t PackageVersion = 1u;
    inline constexpr uint64_t MaximumAssetFileBytes = 1ull * 1024ull * 1024ull * 1024ull;
}
