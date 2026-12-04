#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"
#include <cstring>

// Internal module initialization callbacks. Modules register narrow startup
// functions instead of implementing a general-purpose lifecycle class.
// The module wrapper invokes these after the library is loaded and before
// reflected class contributions are registered.
struct FModuleStartupRegistry
{
    using FStartupFn = bool(*)(const FString& ModuleName);

    struct FEntry
    {
        const char* SourceFile;
        int32_t SourceLine;
        FStartupFn Startup;
    };

    static TArray<FEntry>& GetEntries()
    {
        static TArray<FEntry> Entries;
        return Entries;
    }

    static bool Register(const char* SourceFile, int32_t SourceLine, FStartupFn Startup)
    {
        if (!SourceFile || !Startup)
        {
            return false;
        }

        TArray<FEntry>& Entries = GetEntries();
        for (const FEntry& Existing : Entries)
        {
            if (Existing.SourceLine == SourceLine &&
                std::strcmp(Existing.SourceFile, SourceFile) == 0)
            {
                return Existing.Startup == Startup;
            }
        }

        // Static initialization order across translation units is unspecified.
        // Keep callbacks in a deterministic source-file/line order instead of
        // making startup behavior depend on which global registrar ran first.
        FEntry NewEntry{ SourceFile, SourceLine, Startup };
        int32_t InsertAt = Entries.Num();
        for (int32_t Index = 0; Index < Entries.Num(); ++Index)
        {
            const int32_t FileOrder = std::strcmp(SourceFile, Entries[Index].SourceFile);
            if (FileOrder < 0 ||
                (FileOrder == 0 && SourceLine < Entries[Index].SourceLine))
            {
                InsertAt = Index;
                break;
            }
        }

        Entries.Add(NewEntry);
        for (int32_t Index = Entries.Num() - 1; Index > InsertAt; --Index)
        {
            Entries[Index] = Entries[Index - 1];
        }
        Entries[InsertAt] = NewEntry;
        return true;
    }

    static bool RunAll(const FString& ModuleName)
    {
        for (const FEntry& Entry : GetEntries())
        {
            if (!Entry.Startup || !Entry.Startup(ModuleName))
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
    FModuleStartupRegistrar(
        const char* SourceFile,
        int32_t SourceLine,
        FModuleStartupRegistry::FStartupFn Startup)
    {
        FModuleStartupRegistry::Register(SourceFile, SourceLine, Startup);
    }
};

#define TELOS_JOIN_MODULE_STARTUP_IMPL(A, B) A##B
#define TELOS_JOIN_MODULE_STARTUP(A, B) TELOS_JOIN_MODULE_STARTUP_IMPL(A, B)

// Function signature: bool FunctionName(const FString& ModuleName)
#define REGISTER_MODULE_STARTUP(FunctionName) \
    namespace { \
        static FModuleStartupRegistrar TELOS_JOIN_MODULE_STARTUP(GModuleStartupRegistrar_, __LINE__)( \
            __FILE__, __LINE__, &FunctionName \
        ); \
    }
