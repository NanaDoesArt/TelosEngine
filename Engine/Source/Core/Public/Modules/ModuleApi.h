#pragma once

#include <cstdint>

// This header intentionally contains no engine containers, C++ classes, STL types,
// exceptions, or ownership-bearing smart pointers. It defines the binary handshake
// between the process host and a module image.
//
// Keep the table append-only within an ABI version. Any incompatible layout or
// calling-contract change requires a new ABI version.
inline constexpr uint32_t TELOS_MODULE_ABI_VERSION = 1;

struct FModuleApiV1
{
    uint32_t AbiVersion;
    uint32_t StructSize;
    const char* ModuleName;
    uint32_t LifetimePolicy;

    // All objects are opaque to the host. Creation and destruction are paired
    // inside the module image that owns the concrete C++ type.
    void* (*CreateInstance)();
    void (*DestroyInstance)(void* Instance);

    // Return 1 for success and 0 for failure. No exception may cross this table.
    uint8_t (*Startup)(void* Instance);
    uint8_t (*Shutdown)(void* Instance);
    uint8_t (*Finalize)(void* Instance);
    uint8_t (*SupportsDetach)(const void* Instance);
};

using FGetModuleApiFn = const FModuleApiV1* (*)(uint32_t RequestedAbiVersion);
