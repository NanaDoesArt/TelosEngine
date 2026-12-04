#pragma once

#include <cstdint>
#include <type_traits>

// Versioned C ABI contract between the generated host executable and Launch.
// Keep this as a standard-layout, trivially-copyable structure containing only
// fixed-width values and borrowed C strings.
inline constexpr std::uint32_t TELOS_BOOT_GRAPH_ABI_VERSION = 1;

struct FBootGraphV1
{
    std::uint32_t AbiVersion;
    std::uint32_t StructSize;
    std::int32_t ModuleCount;
    const char* const* Modules;
};

static_assert(std::is_standard_layout_v<FBootGraphV1> &&
              std::is_trivially_copyable_v<FBootGraphV1>);

using FGetBootGraphV1Fn = const FBootGraphV1* (*)(std::uint32_t RequestedVersion);
