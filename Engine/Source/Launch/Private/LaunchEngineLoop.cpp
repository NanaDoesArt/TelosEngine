#include "LaunchEngineLoop.h"
#include "Modules/BootGraph.h"

#include "Core.h"
#include "Config/ConfigSystem.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Async/ThreadPool.h"
#include "Diagnostics/EngineDiagnostics.h"
#include "Engine/DefaultEngine.h"
#include "Modules/ModuleManager.h"
#include "Object/Object.h"
#include "Object/ObjectRegistry.h"
#include "FramePacer.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <memory>
#include <string>

FEngineLoop GEngineLoop;

FEngineLoop::~FEngineLoop() = default;

namespace
{
    constexpr double MaxSimulationDeltaSeconds = 0.25;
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
    ExitCode = 0;
    LastTickTimeSeconds = 0.0;
    ConfiguredEngineClass.clear();
    ArgumentCount = argc;
    Arguments = argv;
    // An absent config file must not silently impose a 60 FPS cap. VSync is a
    // separate presentation setting and can be enabled by the game explicitly.
    TargetFrameRate = 0.0;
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

    // Config is a boot module, so its service is available only after the boot graph
    // has been loaded. Keep all config discovery and file validation inside that service.
    FConfigSystem& Config = FConfigSystem::Get();
    FString ConfigError;
    if (!Config.Initialize(ArgumentCount, Arguments, &ConfigError))
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: {}", ConfigError.CStr());
        return 3;
    }

    const FString ConfiguredClass = Config.GetString("Engine", "EngineClass");
    TargetFrameRate = Config.GetValue<double>("Engine", "FrameRate", 0.0);
    if (!std::isfinite(TargetFrameRate) || TargetFrameRate < 0.0)
    {
        TELOS_LOG(LogCore, Warning,
            "[Launch] Invalid Engine.FrameRate {}; using uncapped frame pacing.", TargetFrameRate);
        TargetFrameRate = 0.0;
    }
    if (!ConfiguredClass.IsEmpty())
        ConfiguredEngineClass = ConfiguredClass.CStr();

    if (!Config.GetLoadedPath().IsEmpty())
    {
        TELOS_LOG(
            LogCore,
            Info,
            "[Launch] Engine config '{}': EngineClass={}",
            Config.GetLoadedPath().CStr(),
            ConfiguredEngineClass.empty() ? "RDefaultEngine" : ConfiguredEngineClass.c_str()
        );
    }
    else
    {
        TELOS_LOG(LogCore, Info, "[Launch] No Config/Engine.ini found; using built-in defaults.");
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
                Config.GetLoadedPath().IsEmpty() ? "<command line>" : Config.GetLoadedPath().CStr(),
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
    if (!Config.ApplyObjectConfig(*GEngine, &ObjectConfigError))
    {
        TELOS_LOG(LogCore, Error, "[Launch] Fatal: could not apply engine object config: {}", ObjectConfigError.CStr());
        Destroy(GEngine);
        GEngine = nullptr;
        return 7;
    }

    // Subscribe before Init(): engine initialization itself is allowed to request shutdown.
    EngineExitHandle = GEngine->OnExitRequested.AddRaw(this, &FEngineLoop::RequestExit);
    try
    {
        GEngine->Init();
        if (!IsExitRequested())
            GEngine->Start();
    }
    catch (const std::exception& Exception)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Engine startup hook threw: {}", Exception.what());
        return 8;
    }
    catch (...)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Engine startup hook threw an unknown exception.");
        return 8;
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

void FEngineLoop::Start()
{
    if (State != EState::Initialized)
    {
        return;
    }

    while (!IsExitRequested() && GEngine)
    {
        Tick();
    }
}

void FEngineLoop::Tick()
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

    try
    {
        GEngine->Tick(FrameTime);
    }
    catch (const std::exception& Exception)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Engine Tick() threw: {}", Exception.what());
        ExitCode = 9;
        RequestExit();
    }
    catch (...)
    {
        TELOS_LOG(LogCore, Error, "[Launch] Engine Tick() threw an unknown exception.");
        ExitCode = 9;
        RequestExit();
    }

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
        try
        {
            GEngine->Shutdown();
        }
        catch (const std::exception& Exception)
        {
            TELOS_LOG(LogCore, Error, "[Launch] Engine Shutdown() threw: {}", Exception.what());
            ExitCode = ExitCode == 0 ? 10 : ExitCode;
        }
        catch (...)
        {
            TELOS_LOG(LogCore, Error, "[Launch] Engine Shutdown() threw an unknown exception.");
            ExitCode = ExitCode == 0 ? 10 : ExitCode;
        }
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

