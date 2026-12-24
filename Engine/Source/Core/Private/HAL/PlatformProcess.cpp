#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"

#include <chrono>
#include <thread>
#include <filesystem>
#include <system_error>
#include <string>
#include <vector>
#include <cstdlib>
#include <mutex>

#if defined(__APPLE__)
    #include <mach-o/dyld.h>
#elif !defined(_WIN32)
    #include <unistd.h>
    #include <sys/types.h>
    #include <sys/wait.h>
    #include <cerrno>
#endif

#if defined(_WIN32)
    #include <Windows.h>
#else
    #include <dlfcn.h>
#endif

namespace
{
#if defined(_WIN32)
    std::string QuoteWindowsArgument(const char* Argument)
    {
        const std::string Value = Argument ? Argument : "";
        if (!Value.empty() && Value.find_first_of(" \t\n\v\"") == std::string::npos)
        {
            return Value;
        }

        std::string Quoted = "\"";
        size_t Backslashes = 0;
        for (char Character : Value)
        {
            if (Character == '\\')
            {
                ++Backslashes;
                continue;
            }

            if (Character == '"')
            {
                Quoted.append(Backslashes * 2 + 1, '\\');
                Quoted += '"';
                Backslashes = 0;
                continue;
            }

            Quoted.append(Backslashes, '\\');
            Backslashes = 0;
            Quoted += Character;
        }

        Quoted.append(Backslashes * 2, '\\');
        Quoted += '"';
        return Quoted;
    }

    std::string DescribeWindowsError(DWORD ErrorCode)
    {
        char ErrorBuffer[1024]{};
        const DWORD ErrorLength = FormatMessageA(
            FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr,
            ErrorCode,
            MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
            ErrorBuffer,
            static_cast<DWORD>(sizeof(ErrorBuffer)),
            nullptr);

        std::string Message = "Win32 error " + std::to_string(ErrorCode);
        if (ErrorLength > 0)
        {
            std::string Description(ErrorBuffer, ErrorLength);
            while (!Description.empty()
                && (Description.back() == '\r' || Description.back() == '\n'))
                Description.pop_back();
            Message += ": " + Description;
        }
        return Message;
    }

    void SetWindowsProcessError(
        FString* OutError,
        const char* Action,
        const FString& Executable,
        DWORD ErrorCode)
    {
        if (!OutError)
            return;

        std::string Message = Action ? Action : "Child process operation failed";
        Message += " '";
        Message.append(Executable.CStr(), static_cast<std::size_t>(Executable.Len()));
        Message += "': ";
        Message += DescribeWindowsError(ErrorCode);
        *OutError = FString(Message.c_str());
    }
#endif
}

void* FPlatformProcess::GetDllHandle(const FString& ModuleName, FString* OutError)
{
    if (OutError)
        OutError->Empty();

    // Convert "Engine_Core" or "Engine::Core" -> "Engine-Core".
    std::string Raw(ModuleName.CStr());
    for (size_t pos = 0; (pos = Raw.find("::", pos)) != std::string::npos; )
        Raw.replace(pos, 2, "-");
    for (char& Character : Raw)
        if (Character == '_')
            Character = '-';

#if defined(_WIN32)
    const FString FileName = FString("Telos-") + Raw.c_str() + ".dll";
#elif defined(__APPLE__)
    const FString FileName = FString("libTelos-") + Raw.c_str() + ".dylib";
#else
    const FString FileName = FString("libTelos-") + Raw.c_str() + ".so";
#endif

    // Project packaging stages every dynamic module beside the executable.
    // Resolve that package-relative path explicitly instead of relying on the
    // process working directory or platform-specific bare-name search rules.
    const FString ExecutablePath = GetExecutablePath();
    const std::filesystem::path LibraryPath = ExecutablePath.IsEmpty()
        ? std::filesystem::path(FileName.CStr())
        : std::filesystem::path(ExecutablePath.CStr()).parent_path() / FileName.CStr();
    const std::string FullLibraryPath = LibraryPath.string();

#if defined(_WIN32)
    HMODULE Handle = LoadLibraryA(FullLibraryPath.c_str());
    if (!Handle && OutError)
    {
        const DWORD ErrorCode = GetLastError();
        char ErrorBuffer[1024]{};
        const DWORD ErrorLength = FormatMessageA(
            FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr,
            ErrorCode,
            MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
            ErrorBuffer,
            static_cast<DWORD>(sizeof(ErrorBuffer)),
            nullptr);

        std::string Message = "LoadLibraryA('" + FullLibraryPath + "') failed with Win32 error "
            + std::to_string(ErrorCode);
        if (ErrorLength > 0)
        {
            Message += ": ";
            Message.append(ErrorBuffer, ErrorLength);
        }
        *OutError = FString(Message.c_str());
    }
    return static_cast<void*>(Handle);
#else
    // Clear any previous loader error so dlerror() below belongs to this attempt.
    (void)dlerror();
    void* Handle = dlopen(FullLibraryPath.c_str(), RTLD_LAZY | RTLD_LOCAL);
    if (!Handle && OutError)
    {
        const char* LoaderError = dlerror();
        std::string Message = "dlopen('" + FullLibraryPath + "') failed";
        if (LoaderError)
        {
            Message += ": ";
            Message += LoaderError;
        }
        *OutError = FString(Message.c_str());
    }
    return Handle;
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

bool FPlatformProcess::AddExecutableDirectoryToLibrarySearchPath(const FString& Executable)
{
    if (Executable.IsEmpty())
        return false;

#if defined(_WIN32)
    // Windows' default DLL search order already includes the directory containing
    // the child process executable. No process-wide environment change is needed.
    return true;
#else
    const std::filesystem::path ExecutablePath(Executable.CStr());
    const std::filesystem::path Directory = ExecutablePath.parent_path();
    if (Directory.empty())
        return false;

#if defined(__APPLE__)
    constexpr const char* LibraryPathVariable = "DYLD_LIBRARY_PATH";
#else
    constexpr const char* LibraryPathVariable = "LD_LIBRARY_PATH";
#endif

    const std::string DirectoryString = Directory.string();
    if (DirectoryString.empty())
        return false;

    // Shader compilation can be requested concurrently. Serialize modifications to
    // the inherited process environment so two tool launches cannot overwrite one
    // another's directory additions.
    static std::mutex EnvironmentMutex;
    const std::lock_guard<std::mutex> Lock(EnvironmentMutex);

    const char* ExistingValuePointer = std::getenv(LibraryPathVariable);
    const std::string ExistingValue = ExistingValuePointer ? ExistingValuePointer : "";

    size_t EntryStart = 0;
    while (EntryStart <= ExistingValue.size())
    {
        const size_t EntryEnd = ExistingValue.find(':', EntryStart);
        const size_t EntryLength = EntryEnd == std::string::npos
            ? ExistingValue.size() - EntryStart
            : EntryEnd - EntryStart;
        if (ExistingValue.compare(EntryStart, EntryLength, DirectoryString) == 0)
            return true;
        if (EntryEnd == std::string::npos)
            break;
        EntryStart = EntryEnd + 1;
    }

    std::string UpdatedValue = DirectoryString;
    if (!ExistingValue.empty())
    {
        UpdatedValue.push_back(':');
        UpdatedValue += ExistingValue;
    }
    return setenv(LibraryPathVariable, UpdatedValue.c_str(), 1) == 0;
#endif
}

bool FPlatformProcess::ExecProcess(
    const FString& Executable,
    const TArray<FString>& Arguments,
    const FString& WorkingDirectory,
    int32_t& OutReturnCode,
    FString* OutError)
{
    OutReturnCode = -1;
    if (OutError)
        OutError->Empty();
    if (Executable.IsEmpty())
    {
        if (OutError)
            *OutError = FString("Cannot launch a child process with an empty executable path.");
        return false;
    }

#if defined(_WIN32)
    std::string CommandLine = QuoteWindowsArgument(Executable.CStr());
    for (const FString& Argument : Arguments)
    {
        CommandLine += ' ';
        CommandLine += QuoteWindowsArgument(Argument.CStr());
    }

    std::vector<char> MutableCommandLine(CommandLine.begin(), CommandLine.end());
    MutableCommandLine.push_back('\0');

    STARTUPINFOA StartupInfo{};
    StartupInfo.cb = sizeof(StartupInfo);
    StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    StartupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    StartupInfo.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    StartupInfo.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION ProcessInfo{};

    const BOOL bCreated = CreateProcessA(
        Executable.CStr(),
        MutableCommandLine.data(),
        nullptr,
        nullptr,
        TRUE,
        0,
        nullptr,
        WorkingDirectory.IsEmpty() ? nullptr : WorkingDirectory.CStr(),
        &StartupInfo,
        &ProcessInfo);
    if (!bCreated)
    {
        const DWORD ErrorCode = GetLastError();
        SetWindowsProcessError(OutError, "CreateProcessA failed for", Executable, ErrorCode);
        return false;
    }

    const DWORD WaitResult = WaitForSingleObject(ProcessInfo.hProcess, INFINITE);
    DWORD ExitCode = static_cast<DWORD>(-1);
    const BOOL bReadExitCode = WaitResult == WAIT_OBJECT_0
        && GetExitCodeProcess(ProcessInfo.hProcess, &ExitCode);
    const DWORD WaitError = WaitResult == WAIT_FAILED ? GetLastError() : ERROR_GEN_FAILURE;
    CloseHandle(ProcessInfo.hThread);
    CloseHandle(ProcessInfo.hProcess);

    if (!bReadExitCode)
    {
        SetWindowsProcessError(
            OutError,
            WaitResult == WAIT_OBJECT_0
                ? "Could not read the child-process exit code for"
                : "Waiting for child process failed for",
            Executable,
            WaitError);
        return false;
    }

    OutReturnCode = static_cast<int32_t>(ExitCode);
    return true;
#else
    std::vector<char*> Argv;
    Argv.reserve(static_cast<size_t>(Arguments.Num()) + 2);
    Argv.push_back(const_cast<char*>(Executable.CStr()));
    for (const FString& Argument : Arguments)
    {
        Argv.push_back(const_cast<char*>(Argument.CStr()));
    }
    Argv.push_back(nullptr);

    const pid_t Child = fork();
    if (Child < 0)
    {
        return false;
    }

    if (Child == 0)
    {
        if (!WorkingDirectory.IsEmpty() && chdir(WorkingDirectory.CStr()) != 0)
        {
            _exit(126);
        }

        if (Executable.Contains("/"))
        {
            execv(Executable.CStr(), Argv.data());
        }
        else
        {
            execvp(Executable.CStr(), Argv.data());
        }
        _exit(127);
    }

    int Status = 0;
    pid_t WaitResult = 0;
    do
    {
        WaitResult = waitpid(Child, &Status, 0);
    } while (WaitResult < 0 && errno == EINTR);

    if (WaitResult < 0)
    {
        return false;
    }

    if (WIFEXITED(Status))
    {
        OutReturnCode = WEXITSTATUS(Status);
    }
    else if (WIFSIGNALED(Status))
    {
        OutReturnCode = 128 + WTERMSIG(Status);
    }
    else
    {
        OutReturnCode = -1;
    }
    return true;
#endif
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
    const double TargetSeconds = FPlatformTime::Seconds() + Seconds;

    constexpr double SpinThresholdSeconds = 0.001;
    if (Seconds > SpinThresholdSeconds)
    {
        std::this_thread::sleep_for(std::chrono::duration<double>(Seconds - SpinThresholdSeconds));
    }
    while (FPlatformTime::Seconds() < TargetSeconds)
    {
        std::this_thread::yield();
    }
}
