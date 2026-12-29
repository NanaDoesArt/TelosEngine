#pragma once
#include "CoreAPI.h"
#include "Containers/String.h"
#include "Containers/Array.h"

struct Core_API FPlatformProcess
{
    // Loads a dynamic library (.dll on Windows, .so on Linux, .dylib on macOS)
    // Loads the project-staged module next to the running executable.
    // OutError receives the platform loader diagnostic when loading fails.
    static void* GetDllHandle(const FString& ModuleName, FString* OutError = nullptr);
    static void FreeDllHandle(void* DllHandle);
    static void* GetDllExport(void* DllHandle, const char* ProcName);

    // Looks up an exported symbol from the running host executable (e.g., GetBootGraphV1)
    static void* GetMainExecutableExport(const char* ProcName);

    // Returns the absolute path to the running executable, or an empty string on failure.
    static FString GetExecutablePath();

    // Returns the process current working directory, or an empty string on failure.
    static FString GetWorkingDirectory();

    // Starts a child process without invoking a shell, waits for it to finish, and returns
    // its exit code. Arguments are passed as individual argv entries. Returns false only
    // when the process could not be created or waited on.
    static bool ExecProcess(
        const FString& Executable,
        const TArray<FString>& Arguments,
        const FString& WorkingDirectory,
        int32_t& OutReturnCode,
        FString* OutError = nullptr);

    // Adds the executable's directory to the dynamic-library search path inherited by
    // child processes. Windows already searches the application directory by default;
    // POSIX platforms update their loader-path environment variable. Repeated calls are safe.
    static bool AddExecutableDirectoryToLibrarySearchPath(const FString& Executable);

    // Sleeps the calling thread. Negative values return immediately.
    static void SleepSeconds(double Seconds);
};
