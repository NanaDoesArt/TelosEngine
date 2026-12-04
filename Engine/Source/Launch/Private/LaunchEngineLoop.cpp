#include "LaunchEngineLoop.h"
#include "Core.h"
#include "Config/ConfigFile.h"
#include "HAL/PlatformProcess.h"
#include "Async/ThreadPool.h"
#include "Logging/ConsoleDashboard.h"
#include "Modules/ModuleManager.h"
#include "Object/ObjectRegistry.h"
#include "Application/SurfaceApplication.h"
#include "Window/SurfaceWindow.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <system_error>

FEngineLoop GEngineLoop;

using GetBootModulesFn = const char* const* (*)(int*);

namespace
{
    std::string GetArgumentValue(int argc, char* argv[], const char* Prefix)
    {
        const std::string PrefixString(Prefix ? Prefix : "");
        if (PrefixString.empty())
        {
            return {};
        }

        for (int Index = 1; Index < argc; ++Index)
        {
            if (!argv[Index])
            {
                continue;
            }

            const std::string Argument(argv[Index]);
            if (Argument.size() >= PrefixString.size() &&
                Argument.compare(0, PrefixString.size(), PrefixString) == 0)
            {
                return Argument.substr(PrefixString.size());
            }
        }
        return {};
    }

    // Resolves Config/Engine.ini. An explicit path (argument or environment variable) must
    // exist; the default search is allowed to find nothing, in which case the loop boots
    // plain REngine.
    bool ResolveEngineConfigPath(int argc, char* argv[], std::string& OutPath, std::string& OutError)
    {
        OutPath.clear();
        OutError.clear();

        std::string Explicit = GetArgumentValue(argc, argv, "--EngineConfig=");
        if (Explicit.empty())
        {
            Explicit = GetArgumentValue(argc, argv, "-EngineConfig=");
        }
        if (Explicit.empty())
        {
            if (const char* Environment = std::getenv("TELOS_ENGINE_CONFIG"))
            {
                Explicit = Environment;
            }
        }

        if (!Explicit.empty())
        {
            std::error_code Error;
            const std::filesystem::path Path(Explicit);
            if (!std::filesystem::is_regular_file(Path, Error))
            {
                OutError = "Engine config file not found: " + Explicit;
                return false;
            }

            Error.clear();
            const std::filesystem::path Absolute = std::filesystem::absolute(Path, Error);
            OutPath = Error ? Path.string() : Absolute.string();
            return true;
        }

        // The executable's own project config must win over the current working
        // directory. This prevents launching Game from an Editor/workspace directory
        // from accidentally selecting another project's settings.
        std::error_code Error;
        if (argc > 0 && argv[0] && argv[0][0] != '\0')
        {
            const std::filesystem::path Executable = std::filesystem::absolute(argv[0], Error);
            if (!Error)
            {
                const std::filesystem::path Candidate =
                    Executable.parent_path() / "Config" / "Engine.ini";
                Error.clear();
                if (std::filesystem::is_regular_file(Candidate, Error))
                {
                    OutPath = Candidate.string();
                    return true;
                }
            }
        }

        // Development fallback: the working directory may be the project root or a
        // build output directory below it. The executable-relative project config wins.
        Error.clear();
        std::filesystem::path Directory = std::filesystem::current_path(Error);
        if (!Error)
        {
            for (int Depth = 0; Depth < 8 && !Directory.empty(); ++Depth)
            {
                const std::filesystem::path Candidate = Directory / "Config" / "Engine.ini";
                Error.clear();
                if (std::filesystem::is_regular_file(Candidate, Error))
                {
                    OutPath = Candidate.string();
                    return true;
                }

                const std::filesystem::path Parent = Directory.parent_path();
                if (Parent == Directory)
                {
                    break;
                }
                Directory = Parent;
            }
        }

        return true;
    }
}

int FEngineLoop::PreInit(int argc, char* argv[])
{
    // A second PreInit (embedding, in-process tests) starts a fresh run, not a continuation.
    bExitRequested.store(false, std::memory_order_relaxed);
    FrameNumber = 0;
    LastTickTimeSeconds = 0.0;
    SmoothedDeltaSeconds = 0.0;
    WorstDeltaSeconds = 0.0;
    WorstWindowStartSeconds = 0.0;
    WorstReportedSeconds = 0.0;
    FrameHistoryCount = 0;
    FrameHistoryNext = 0;
    FrameHistoryMilliseconds.fill(0.0);
    ConfiguredEngineClass.clear();
    EngineConfigPath.clear();

    TELOS_LOG(LogCore, Info, "[Launch] Engine PreInit...");
    FObjectRegistry::Get().BindGameThread();
    FPlatformTime::InitTiming();
    FThreadPool::Get().Init();

    std::string ConfigPath;
    std::string ConfigError;
    if (!ResolveEngineConfigPath(argc, argv, ConfigPath, ConfigError))
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: {}", ConfigError.c_str());
        return 3;
    }

    if (!ConfigPath.empty())
    {
        FConfigFile Config;
        FString LoadError;
        if (!FConfigFile::LoadFromFile(FString(ConfigPath.c_str()), Config, &LoadError))
        {
            TELOS_LOG(LogCore, Error, "[Launch] Fatal: {}", LoadError.CStr());
            return 4;
        }

        EngineConfigPath = ConfigPath;
        const FString ConfiguredClass = Config.GetValue("Engine", "EngineClass");
        if (!ConfiguredClass.IsEmpty())
        {
            ConfiguredEngineClass = ConfiguredClass.CStr();
        }

        TELOS_LOG(
            LogCore,
            Info,
            "[Launch] Engine config '{}': EngineClass={}",
            EngineConfigPath.c_str(),
            ConfiguredEngineClass.empty() ? "REngine" : ConfiguredEngineClass.c_str()
        );
    }
    else
    {
        TELOS_LOG(LogCore, Info, "[Launch] No Config/Engine.ini found; using REngine.");
    }

    return 0;
}

int32 FEngineLoop::Init()
{
    TELOS_LOG(LogCore, Info, "[Launch] Engine Init: Loading boot modules...");

    auto GetModulesFunc = reinterpret_cast<GetBootModulesFn>(
        FPlatformProcess::GetMainExecutableExport("GetBootModules")
    );

    if (!GetModulesFunc)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: GetBootModules() not found in host executable.");
        return 1;
    }

    int ModuleCount = 0;
    const char* const* Modules = GetModulesFunc(&ModuleCount);

    for (int Index = 0; Index < ModuleCount; ++Index)
    {
        if (!FModuleManager::Get().LoadModule(Modules[Index]))
        {
            TELOS_LOG(LogCore, Error, "[Launch] Fatal: Required boot module '{}' failed to load. Aborting startup.", Modules[Index]);
            // Return error directly; EngineMain() calls Exit() which drains FThreadPool before unloading modules
            return 2;
        }
    }
    
    // The configured class must be resolved after the boot modules are loaded: a class in an
    // unloaded module does not exist yet. The config names either the canonical reflected path
    // or the compiler-qualified C++ type name.
    FObjectRegistry& Registry = FObjectRegistry::Get();

    const FClassInfo* EngineClass = nullptr;
    if (!ConfiguredEngineClass.empty())
    {
        EngineClass = Registry.ResolveClass<REngine>(FString(ConfiguredEngineClass.c_str()));
        if (!EngineClass)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[Launch] Fatal: configured engine class '{}' from '{}' is not registered or does not derive from '{}'. "
                "The class's module must be a boot module; use its canonical path or qualified C++ type name.",
                ConfiguredEngineClass.c_str(),
                EngineConfigPath.empty() ? "<command line>" : EngineConfigPath.c_str(),
                REngine::StaticClassName()
            );
            return 3;
        }
    }

    // Every object needs an owner. The Launch module cannot unload before the engine instance
    // is destroyed, which is exactly the lifetime an engine root wants.
    RObject* EngineOuter = Registry.GetOrCreateModuleScope(FString(TELOS_CURRENT_MODULE_NAME));
    if (!EngineOuter)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: could not create the Launch module scope for GEngine.");
        return 4;
    }

    GEngine = EngineClass
        ? NewObject<REngine>(EngineOuter, EngineClass)
        : NewObject<RDefaultEngine>(EngineOuter);

    if (!GEngine)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: failed to construct the engine instance.");
        return 5;
    }

    GEngine->Init(this);
    GEngine->Start();
    
    StartTimeSeconds = FPlatformTime::Seconds();
    LastTickTimeSeconds = 0.0;
    WorstWindowStartSeconds = StartTimeSeconds;

    const std::string CapText = TargetFrameRate > 0.0
        ? std::format("{:.0f} FPS", TargetFrameRate)
        : std::string("uncapped");

    TELOS_LOG(LogCore, Info, "[Launch] Main loop started: {}. Press Ctrl+C to stop.", CapText);

    return 0;
}

void FEngineLoop::Tick()
{
    const double FrameStart = FPlatformTime::Seconds();

    double DeltaSeconds = 0.0;
    if (LastTickTimeSeconds > 0.0)
    {
        DeltaSeconds = FrameStart - LastTickTimeSeconds;
    }
    LastTickTimeSeconds = FrameStart;

    if (DeltaSeconds > MaxDeltaSeconds)
    {
        DeltaSeconds = MaxDeltaSeconds;
    }

    ++FrameNumber;

    if (DeltaSeconds > 0.0)
    {
        SmoothedDeltaSeconds = (SmoothedDeltaSeconds <= 0.0)
            ? DeltaSeconds
            : SmoothedDeltaSeconds + (DeltaSeconds - SmoothedDeltaSeconds) * DeltaSmoothing;
    }

    WorstDeltaSeconds = std::max(WorstDeltaSeconds, DeltaSeconds);
    if (FrameStart - WorstWindowStartSeconds >= 1.0)
    {
        WorstReportedSeconds = WorstDeltaSeconds;
        WorstDeltaSeconds = 0.0;
        WorstWindowStartSeconds = FrameStart;
    }

    FrameHistoryMilliseconds[FrameHistoryNext] = DeltaSeconds * 1000.0;
    FrameHistoryNext = (FrameHistoryNext + 1) % FrameHistorySize;
    if (FrameHistoryCount < FrameHistorySize)
    {
        ++FrameHistoryCount;
    }
    
    GEngine->Tick(DeltaSeconds);
    
    // 2. The console dashboard. TryEnable() is a no-op once it has succeeded, and stays off when
    //    stdout is redirected, so this needs no switch: the console is simply the current front-end.
    FConsoleDashboard::Get().TryEnable();
    UpdateDashboard();

    // 3. Frame cap. Sleeping here keeps the CPU idle instead of spinning a full core.
    ThrottleFrame(FrameStart);
}

void FEngineLoop::Exit()
{
    if (GEngine)
    {
        GEngine->Shutdown();

        // Destroy the engine root before modules unload. A configured engine subclass lives in
        // a later-booting module, so leaving the instance in the Launch module's scope would
        // pin that module's classes and keep its DLL alive during teardown.
        Destroy(GEngine);
        GEngine = nullptr;
    }

    // Hand the console back before shutdown logging starts, so those lines are plain text and
    // append below the last dashboard frame instead of being swallowed by it.
    FConsoleDashboard::Get().Disable();

    TELOS_LOG(LogCore, Info, "[Launch] Engine Exit: Draining async tasks & unloading modules...");

    // 1. Drain worker pool first so no background task runs while module DLLs unload
    FThreadPool::Get().Shutdown();

    // 2. Unload all modules in reverse boot order (safe on partial startup or repeated calls)
    FModuleManager::Get().UnloadAllModules();

    // 3. Audit survivors and destroy class default objects. Must run after every module is gone:
    //    the deleters live in those DLLs.
    FObjectRegistry::Get().Shutdown();

    TELOS_LOG(LogCore, Info, "[Launch] Engine stopped after {} frame(s).", FrameNumber);

    // Last: flushes the log file and drops the logger. Nothing may log after this point.
    FLog::Shutdown();
}

void FEngineLoop::UpdateDashboard()
{
    const FObjectRegistry& Registry = FObjectRegistry::Get();

    FDashboardStats Stats;
    Stats.Title = "TELOS";
    Stats.Status = "RUNNING";
    Stats.FrameNumber = FrameNumber;
    Stats.Fps = SmoothedDeltaSeconds > 0.0 ? 1.0 / SmoothedDeltaSeconds : 0.0;
    Stats.FrameMilliseconds = SmoothedDeltaSeconds * 1000.0;
    // Before the first full second has elapsed there is no completed window yet, so report the
    // worst frame seen so far instead of a hard zero.
    Stats.WorstFrameMilliseconds = std::max(WorstReportedSeconds, WorstDeltaSeconds) * 1000.0;
    Stats.UptimeSeconds = FPlatformTime::Seconds() - StartTimeSeconds;
    Stats.LiveObjects = Registry.GetLiveObjectCount();
    Stats.RegisteredClasses = Registry.GetRegisteredClassCount();
    Stats.LoadedModules = FModuleManager::Get().GetLoadedModuleCount();
    Stats.WorkerThreads = static_cast<int32_t>(FThreadPool::Get().GetThreadCount());

    // Rotate the ring so the graph reads oldest -> newest.
    std::array<double, FrameHistorySize> Ordered{};
    for (int32_t Index = 0; Index < FrameHistoryCount; ++Index)
    {
        Ordered[Index] = FrameHistoryMilliseconds[
            (FrameHistoryNext + FrameHistorySize - FrameHistoryCount + Index) % FrameHistorySize];
    }
    Stats.FrameHistory = Ordered.data();
    Stats.FrameHistoryCount = FrameHistoryCount;

    FConsoleDashboard::Get().Render(Stats);
}

void FEngineLoop::ThrottleFrame(double FrameStartSeconds)
{
    if (TargetFrameSeconds <= 0.0)
    {
        return;
    }

    const double Remaining = TargetFrameSeconds - (FPlatformTime::Seconds() - FrameStartSeconds);
    if (Remaining > 0.0)
    {
        FPlatformProcess::SleepSeconds(Remaining);
    }
}
