#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"

// Internal module initialization callbacks. Modules register narrow startup
// functions instead of implementing a general-purpose lifecycle class.
// The module wrapper invokes these after the library is loaded and before
// reflected class contributions are registered.
struct FModuleStartupRegistry
{
    using FStartupFn = bool(*)(const FString& ModuleName);

    static TArray<FStartupFn>& GetEntries()
    {
        static TArray<FStartupFn> Entries;
        return Entries;
    }

    static bool Register(FStartupFn Startup)
    {
        if (!Startup)
        {
            return false;
        }

        TArray<FStartupFn>& Entries = GetEntries();
        if (!Entries.Contains(Startup))
        {
            Entries.Add(Startup);
        }
        return true;
    }

    static bool RunAll(const FString& ModuleName)
    {
        for (FStartupFn Startup : GetEntries())
        {
            if (!Startup || !Startup(ModuleName))
            {
                return false;
            }
        }
        return true;
    }
};

class FModuleStartupRegistrar
{
public:
    explicit FModuleStartupRegistrar(FModuleStartupRegistry::FStartupFn Startup)
    {
        FModuleStartupRegistry::Register(Startup);
    }
};

#define TELOS_JOIN_MODULE_STARTUP_IMPL(A, B) A##B
#define TELOS_JOIN_MODULE_STARTUP(A, B) TELOS_JOIN_MODULE_STARTUP_IMPL(A, B)

// Function signature: bool FunctionName(const FString& ModuleName)
#define REGISTER_MODULE_STARTUP(FunctionName) \
    namespace { \
        static FModuleStartupRegistrar TELOS_JOIN_MODULE_STARTUP(GModuleStartupRegistrar_, __LINE__)( \
            &FunctionName \
        ); \
    }
