#pragma once

#include <cstdint>
#include <type_traits>

// Versioned C ABI contract between the generated host executable and Launch.
// Keep this as a standard-layout, trivially-copyable structure containing only
// fixed-width values and borrowed C strings.
inline constexpr std::uint32_t TELOS_BOOT_GRAPH_ABI_VERSION = 2;

struct FBootModuleV2
{
    const char* ModuleName;
    std::int32_t DependencyCount;
    const char* const* Dependencies;
};

struct FBootGraphV2
{
    std::uint32_t AbiVersion;
    std::uint32_t StructSize;
    std::int32_t ModuleCount;
    const FBootModuleV2* Modules;
};

static_assert(std::is_standard_layout_v<FBootModuleV2> &&
              std::is_trivially_copyable_v<FBootModuleV2>);
static_assert(std::is_standard_layout_v<FBootGraphV2> &&
              std::is_trivially_copyable_v<FBootGraphV2>);

using FGetBootGraphV2Fn = const FBootGraphV2* (*)(std::uint32_t RequestedVersion);
