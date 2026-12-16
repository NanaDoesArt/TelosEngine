#pragma once

#include <stdint.h>

#if defined(_WIN32)
    #define TELOS_MODULE_CALL __cdecl
#else
    #define TELOS_MODULE_CALL
#endif

// This header is intentionally C-compatible. It contains no engine containers,
// C++ classes, STL types, exceptions, or ownership-bearing smart pointers.
#define TELOS_MODULE_ABI_VERSION 1u

// Stable numeric values for FModuleAPIV1::LifetimePolicy.
#define TELOS_MODULE_LIFETIME_RESIDENT 1u
#define TELOS_MODULE_LIFETIME_UNLOADABLE 2u
#define TELOS_MODULE_LIFETIME_RELOADABLE 3u

#ifdef __cplusplus
extern "C" {
#endif

// Keep the table append-only within an ABI version. Any incompatible layout or
// calling-contract change requires a new ABI version.
typedef struct FModuleAPIV1
{
    uint32_t AbiVersion;
    uint32_t StructSize;
    const char* ModuleName;
    uint32_t LifetimePolicy;

    // All objects are opaque to the host. Creation and destruction are paired
    // inside the module image that owns the concrete C++ type.
    void* (TELOS_MODULE_CALL *CreateInstance)(void);
    void (TELOS_MODULE_CALL *DestroyInstance)(void* Instance);

    // Return 1 for success and 0 for failure. No exception may cross this table.
    uint8_t (TELOS_MODULE_CALL *Startup)(void* Instance);
    uint8_t (TELOS_MODULE_CALL *Shutdown)(void* Instance);
    uint8_t (TELOS_MODULE_CALL *Finalize)(void* Instance);
    uint8_t (TELOS_MODULE_CALL *SupportsDetach)(const void* Instance);
} FModuleAPIV1;

typedef const FModuleAPIV1* (TELOS_MODULE_CALL *FGetModuleAPIFn)(uint32_t RequestedAbiVersion);

#ifdef __cplusplus
}
#endif
