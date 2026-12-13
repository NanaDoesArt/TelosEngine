#include "LaunchEngineLoop.h"
#include "Modules/BootGraph.h"

#include "Core.h"
#include "Config/ConfigSystem.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Async/ThreadPool.h"
#include "Diagnostics/EngineDiagnostics.h"
#include "Engine/DefaultEngine.h"
#include "Modules/ModuleManager.h"
#include "Object/Object.h"
#include "Object/ObjectRegistry.h"
#include "FramePacer.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <memory>
#include <string>

FEngineLoop GEngineLoop;

FEngineLoop::~FEngineLoop() = default;

namespace
{
    constexpr double MaxSimulationDeltaSeconds = 0.25;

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

    // Resolves the project's packaged config location. Packaging stages Config/ next to
    // the executable, so runtime behavior is independent of the process working directory.
    // Explicit relative paths are intentionally interpreted relative to the working directory.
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
            const FString AbsolutePath = FPaths::GetAbsolutePath(FString(Explicit.c_str()));
            const FString Candidate = AbsolutePath.IsEmpty()
                ? FString(Explicit.c_str())
                : AbsolutePath;

            if (!FPaths::IsRegularFile(Candidate))
            {
                OutError = "Engine config file not found: " + Explicit;
                return false;
            }

            OutPath = Candidate.CStr();
            return true;
        }

        const FString ExecutablePath = FPlatformProcess::GetExecutablePath();
        if (ExecutablePath.IsEmpty())
        {
            OutError = "Could not determine the running executable path.";
            return false;
        }

        const FString ExecutableDirectory = FPaths::GetDirectoryName(ExecutablePath);
        const FString ConfigPath = FPaths::Combine(
            FPaths::Combine(ExecutableDirectory, FString("Config")),
            FString("Engine.ini")
        );

        if (FPaths::IsRegularFile(ConfigPath))
        {
            OutPath = ConfigPath.CStr();
        }

        return true;
    }
}

int FEngineLoop::PreInit(int argc, char* argv[])
{
    if (State != EState::Uninitialized)
    {
        TELOS_LOG(LogCore, Error, "[Launch] PreInit() called when the engine loop is not uninitialized.");
        return 1;
    }

    bExitRequested.store(false, std::memory_order_relaxed);
    FrameNumber = 0;
    LastTickTimeSeconds = 0.0;
    ConfiguredEngineClass.clear();
    EngineConfigPath.clear();
    TargetFrameRate = 60.0;
    FConfigSystem::Get().Reset();
    EngineExitHandle.Reset();
    Diagnostics.reset();
    FramePacer.reset();

    TELOS_LOG(LogCore, Info, "[Launch] Engine PreInit...");
    FObjectRegistry::Get().BindGameThread();
    bObjectRegistryBound = true;
    FPlatformTime::InitTiming();
    FThreadPool::Get().Init();
    bThreadPoolStarted = true;
    State = EState::PreInitialized;

    std::string ConfigPath;
    std::string ConfigError;
    if (!ResolveEngineConfigPath(argc, argv, ConfigPath, ConfigError))
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: {}", ConfigError.c_str());
        return 3;
    }

    if (!ConfigPath.empty())
    {
        FString LoadError;
        const FString ConfigPathValue(ConfigPath.c_str());
        const FString ConfigDirectory = FPaths::GetDirectoryName(ConfigPathValue);
        if (!FConfigSystem::Get().LoadFromDirectory(ConfigDirectory, ConfigPathValue, &LoadError))
        {
            TELOS_LOG(LogCore, Error, "[Launch] Fatal: {}", LoadError.CStr());
            return 4;
        }

        EngineConfigPath = ConfigPath;
        const FString ConfiguredClass = FConfigSystem::Get().GetString("Engine", "EngineClass");
        TargetFrameRate = FConfigSystem::Get().GetValue<double>("Engine", "FrameRate", 60.0);
        if (!ConfiguredClass.IsEmpty())
        {
            ConfiguredEngineClass = ConfiguredClass.CStr();
        }

        TELOS_LOG(
            LogCore,
            Info,
            "[Launch] Engine config '{}': EngineClass={}",
            EngineConfigPath.c_str(),
            ConfiguredEngineClass.empty() ? "RDefaultEngine" : ConfiguredEngineClass.c_str()
        );
    }
    else
    {
        TELOS_LOG(LogCore, Info, "[Launch] No Config/Engine.ini found; using RDefaultEngine.");
    }

    return 0;
}

int32 FEngineLoop::Init()
{
    if (State != EState::PreInitialized)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Init() called before successful PreInit().");
        return 1;
    }

    TELOS_LOG(LogCore, Info, "[Launch] Engine Init: Loading boot modules...");

    auto GetBootGraph = reinterpret_cast<FGetBootGraphFn>(
        FPlatformProcess::GetMainExecutableExport("GetBootGraph")
    );

    if (!GetBootGraph)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: GetBootGraph() not found in host executable.");
        return 2;
    }

    const FBootGraph* BootGraph = GetBootGraph(TELOS_BOOT_GRAPH_ABI_VERSION);
    if (!BootGraph ||
        BootGraph->AbiVersion != TELOS_BOOT_GRAPH_ABI_VERSION ||
        BootGraph->StructSize < sizeof(FBootGraph) ||
        BootGraph->ModuleCount < 0 ||
        (BootGraph->ModuleCount > 0 && !BootGraph->Modules))
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: host executable returned an incompatible boot graph.");
        return 2;
    }

    if (!FModuleManager::Get().RegisterBootGraph(*BootGraph))
    {
        TELOS_LOG(LogCore, Error,
            "[Launch] Fatal: host executable returned an invalid module dependency graph.");
        return 2;
    }

    for (std::int32_t Index = 0; Index < BootGraph->ModuleCount; ++Index)
    {
        const char* ModuleName = BootGraph->Modules[Index].ModuleName;
        if (!ModuleName || !FModuleManager::Get().LoadModule(FString(ModuleName)))
        {
            TELOS_LOG(LogCore, Error, "[Launch] Fatal: Required boot module '{}' failed to load. Aborting startup.", ModuleName ? ModuleName : "<null>");
            return 3;
        }
    }

    // Resolve configured types only after their boot modules have registered reflection metadata.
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
            return 4;
        }
    }

    RObject* EngineOuter = Registry.GetModulePackage(FString(TELOS_CURRENT_MODULE_NAME));
    if (!EngineOuter)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: the Launch module package was not registered for GEngine.");
        return 5;
    }

    GEngine = EngineClass
        ? NewObject<REngine>(EngineOuter, EngineClass)
        : NewObject<RDefaultEngine>(EngineOuter);

    if (!GEngine)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: failed to construct the engine instance.");
        return 6;
    }

    // Apply reflected Config properties after the selected class and its metadata are registered,
    // but before engine initialization consumes those values.
    FString ObjectConfigError;
    if (!FConfigSystem::Get().ApplyObjectConfig(*GEngine, &ObjectConfigError))
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: could not apply engine object config: {}", ObjectConfigError.CStr());
        Destroy(GEngine);
        GEngine = nullptr;
        return 7;
    }

    // Subscribe before Init(): engine initialization itself is allowed to request shutdown.
    EngineExitHandle = GEngine->OnExitRequested.AddRaw(this, &FEngineLoop::RequestExit);
    GEngine->Init();

    if (!IsExitRequested())
    {
        GEngine->Start();
    }

    LastTickTimeSeconds = FPlatformTime::Seconds();
    FramePacer = std::make_unique<FFramePacer>(TargetFrameRate);
    FramePacer->Reset(LastTickTimeSeconds);

    Diagnostics = std::make_unique<FEngineDiagnostics>();
    Diagnostics->BeginSession(LastTickTimeSeconds);

    State = EState::Initialized;

    const std::string CapText = TargetFrameRate > 0.0
        ? std::format("{:.0f} FPS", TargetFrameRate)
        : std::string("uncapped");
    TELOS_LOG(LogCore, Info, "[Launch] Main loop initialized: {}. Press Ctrl+C to stop.", CapText);

    return 0;
}

void FEngineLoop::Run()
{
    if (State != EState::Initialized)
    {
        return;
    }

    while (!IsExitRequested() && GEngine)
    {
        TickFrame();
    }
}

void FEngineLoop::TickFrame()
{
    if (State != EState::Initialized || IsExitRequested() || !GEngine)
    {
        return;
    }

    const double FrameStartSeconds = FPlatformTime::Seconds();
    FFrameTime FrameTime;
    FrameTime.FrameNumber = ++FrameNumber;
    FrameTime.RealTimeSeconds = FrameStartSeconds;
    FrameTime.RealDeltaSeconds = std::max(0.0, FrameStartSeconds - LastTickTimeSeconds);
    FrameTime.DeltaSeconds = std::min(FrameTime.RealDeltaSeconds, MaxSimulationDeltaSeconds);
    LastTickTimeSeconds = FrameStartSeconds;

    GEngine->Tick(FrameTime);

    if (Diagnostics)
    {
        Diagnostics->Tick(FrameTime.FrameNumber, FrameTime.RealDeltaSeconds, FrameTime.RealTimeSeconds);
    }

    if (FramePacer)
    {
        FramePacer->Pace(FrameStartSeconds);
    }
}


void FEngineLoop::Shutdown()
{
    if (State == EState::Uninitialized || State == EState::Shutdown)
    {
        return;
    }

    if (GEngine)
    {
        GEngine->Shutdown();
        if (EngineExitHandle.IsValid())
        {
            GEngine->OnExitRequested.Remove(EngineExitHandle);
        }

        // Destroy the engine root before modules unload. A configured engine subclass lives in
        // a boot module, so its destructor and reflected metadata must remain loaded until here.
        Destroy(GEngine);
        GEngine = nullptr;
    }
    EngineExitHandle.Reset();

    if (Diagnostics)
    {
        Diagnostics->Shutdown();
        Diagnostics.reset();
    }

    FramePacer.reset();

    // Keep the thread pool, object registry, and logger alive if a module refuses
    // teardown. Module shutdown code may still need those services, and a later
    // Shutdown() call must be able to retry the unload.
    if (!FModuleManager::Get().UnloadAllModules())
    {
        TELOS_LOG(LogCore, Error,
            "[Launch] Module teardown is incomplete. Global services remain alive; "
            "Shutdown() may be called again to retry.");
        return;
    }

    if (bThreadPoolStarted)
    {
        FThreadPool::Get().Shutdown();
        bThreadPoolStarted = false;
    }

    if (bObjectRegistryBound)
    {
        FObjectRegistry::Get().Shutdown();
        bObjectRegistryBound = false;
    }

    TELOS_LOG(LogCore, Info, "[Launch] Engine stopped after {} frame(s).", FrameNumber);
    FLog::Shutdown();
    State = EState::Shutdown;
}

