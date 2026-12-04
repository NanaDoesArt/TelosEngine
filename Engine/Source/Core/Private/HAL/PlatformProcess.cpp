#include "HAL/PlatformProcess.h"

#include <chrono>
#include <thread>
#include <filesystem>
#include <system_error>
#include <string>
#include <vector>

#if defined(__APPLE__)
    #include <mach-o/dyld.h>
#elif !defined(_WIN32)
    #include <unistd.h>
#endif

#if defined(_WIN32)
    #include <Windows.h>
#else
    #include <dlfcn.h>
#endif

void* FPlatformProcess::GetDllHandle(const FString& ModuleName)
{
    // Convert "Engine_Core" or "Engine::Core" -> "Engine-Core"
    FString FormattedName = ModuleName;
    // (Or pass "Engine_Core" from manifest and format "Telos-Engine-Core")
    std::string Raw(FormattedName.CStr());
    for (size_t pos = 0; (pos = Raw.find("::", pos)) != std::string::npos; )
    {
        Raw.replace(pos, 2, "-");
    }
    for (char& c : Raw)
    {
        if (c == '_') c = '-';
    }

#if defined(_WIN32)
    FString FileName = FString("Telos-") + Raw.c_str() + ".dll";
    return static_cast<void*>(LoadLibraryA(FileName.CStr()));
#elif defined(__APPLE__)
    FString FileName = FString("libTelos-") + Raw.c_str() + ".dylib";
    return dlopen(FileName.CStr(), RTLD_LAZY | RTLD_LOCAL);
#else
    FString FileName = FString("libTelos-") + Raw.c_str() + ".so";
    return dlopen(FileName.CStr(), RTLD_LAZY | RTLD_LOCAL);
#endif
}

void FPlatformProcess::FreeDllHandle(void* DllHandle)
{
    if (!DllHandle)
    {
        return;
    }

#if defined(_WIN32)
    FreeLibrary(static_cast<HMODULE>(DllHandle));
#else
    dlclose(DllHandle);
#endif
}

void* FPlatformProcess::GetDllExport(void* DllHandle, const char* ProcName)
{
    if (!DllHandle || !ProcName)
    {
        return nullptr;
    }

#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(DllHandle), ProcName));
#else
    return dlsym(DllHandle, ProcName);
#endif
}

void* FPlatformProcess::GetMainExecutableExport(const char* ProcName)
{
    if (!ProcName)
    {
        return nullptr;
    }

#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA(nullptr), ProcName));
#else
    void* MainHandle = dlopen(nullptr, RTLD_LAZY);
    if (!MainHandle)
    {
        return nullptr;
    }
    void* Symbol = dlsym(MainHandle, ProcName);
    dlclose(MainHandle);
    return Symbol;
#endif
}


FString FPlatformProcess::GetExecutablePath()
{
#if defined(_WIN32)
    std::vector<char> Buffer(1024);
    for (;;)
    {
        const DWORD Length = GetModuleFileNameA(nullptr, Buffer.data(), static_cast<DWORD>(Buffer.size()));
        if (Length == 0)
        {
            return {};
        }
        if (Length < Buffer.size() - 1)
        {
            return FString(Buffer.data(), Length);
        }
        Buffer.resize(Buffer.size() * 2);
    }
#elif defined(__APPLE__)
    uint32_t Size = 0;
    _NSGetExecutablePath(nullptr, &Size);
    if (Size == 0)
    {
        return {};
    }

    std::vector<char> Buffer(Size);
    if (_NSGetExecutablePath(Buffer.data(), &Size) != 0)
    {
        return {};
    }

    std::error_code Error;
    const std::filesystem::path Absolute = std::filesystem::absolute(Buffer.data(), Error);
    return Error ? FString(Buffer.data()) : FString(Absolute.string().c_str());
#else
    std::vector<char> Buffer(1024);
    for (;;)
    {
        const ssize_t Length = readlink("/proc/self/exe", Buffer.data(), Buffer.size());
        if (Length < 0)
        {
            return {};
        }
        if (static_cast<size_t>(Length) < Buffer.size())
        {
            return FString(Buffer.data(), static_cast<size_t>(Length));
        }
        Buffer.resize(Buffer.size() * 2);
    }
#endif
}

FString FPlatformProcess::GetWorkingDirectory()
{
    std::error_code Error;
    const std::filesystem::path Directory = std::filesystem::current_path(Error);
    return Error ? FString() : FString(Directory.string().c_str());
}

void FPlatformProcess::SleepSeconds(double Seconds)
{
    if (Seconds <= 0.0)
    {
        return;
    }

#if defined(_WIN32)
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

    // A high-resolution waitable timer is precise to well under a millisecond without touching
    // the system-wide timer resolution the way timeBeginPeriod() does. Plain Sleep() rounds up to
    // the 15.6 ms tick, which turns a 60 FPS frame budget into 30 FPS.
    static HANDLE Timer = CreateWaitableTimerExW(
        nullptr,
        nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_ALL_ACCESS
    );

    if (Timer)
    {
        LARGE_INTEGER DueTime;
        DueTime.QuadPart = -static_cast<LONGLONG>(Seconds * 10'000'000.0);   // 100 ns units
        if (DueTime.QuadPart != 0
            && SetWaitableTimer(Timer, &DueTime, 0, nullptr, nullptr, FALSE))
        {
            WaitForSingleObject(Timer, INFINITE);
            return;
        }
    }
#endif

    // Fallback (and the whole POSIX path): sleep, then yield out the last millisecond in case the
    // OS rounded the sleep up to its timer tick.
    const auto Target = std::chrono::steady_clock::now() + std::chrono::duration<double>(Seconds);

    constexpr double SpinThresholdSeconds = 0.001;
    if (Seconds > SpinThresholdSeconds)
    {
        std::this_thread::sleep_for(std::chrono::duration<double>(Seconds - SpinThresholdSeconds));
    }
    while (std::chrono::steady_clock::now() < Target)
    {
        std::this_thread::yield();
    }
}