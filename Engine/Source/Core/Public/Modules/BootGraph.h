#pragma once

#include <cstdint>
#include <type_traits>
#include "Modules/ModuleApi.h"

// Versioned C ABI contract between the generated host executable and Launch.
// Keep this as a standard-layout, trivially-copyable structure containing only
// fixed-width values and borrowed C strings.
inline constexpr std::uint32_t TELOS_BOOT_GRAPH_ABI_VERSION = 3;

struct FBootModule
{
    const char* ModuleName;
    std::int32_t DependencyCount;
    const char* const* Dependencies;
    // Non-null when this module is compiled into the host executable.
    FGetModuleAPIFn BuiltInAPI;
};

struct FBootGraph
{
    std::uint32_t AbiVersion;
    std::uint32_t StructSize;
    std::int32_t ModuleCount;
    const FBootModule* Modules;
};

static_assert(std::is_standard_layout_v<FBootModule> &&
              std::is_trivially_copyable_v<FBootModule>);
static_assert(std::is_standard_layout_v<FBootGraph> &&
              std::is_trivially_copyable_v<FBootGraph>);

using FGetBootGraphFn = const FBootGraph* (*)(std::uint32_t RequestedVersion);
