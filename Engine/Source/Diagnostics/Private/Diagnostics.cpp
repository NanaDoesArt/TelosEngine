#include "Diagnostics/EngineDiagnostics.h"
#include "Engine/FrameMetrics.h"
#include "Logging/ConsoleDashboard.h"
#include "Object/ObjectRegistry.h"
#include "Modules/ModuleManager.h"
#include "Async/ThreadPool.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

#include <algorithm>
#include <array>
#include <iterator>

void FEngineDiagnostics::BeginSession(double InStartTimeSeconds)
{
    StartTimeSeconds = InStartTimeSeconds;
    SmoothedDeltaSeconds = 0.0;
    WorstDeltaSeconds = 0.0;
    WorstWindowStartSeconds = InStartTimeSeconds;
    WorstReportedSeconds = 0.0;
    FrameHistoryCount = 0;
    FrameHistoryNext = 0;
    std::fill(std::begin(FrameHistoryMilliseconds), std::end(FrameHistoryMilliseconds), 0.0);
}

void FEngineDiagnostics::Tick(uint64_t FrameNumber, double DeltaSeconds, double NowSeconds,
    const FEngineFrameMetrics* EngineFrameMetrics)
{
    if (DeltaSeconds > 0.0)
    {
        SmoothedDeltaSeconds = (SmoothedDeltaSeconds <= 0.0)
            ? DeltaSeconds
            : SmoothedDeltaSeconds + (DeltaSeconds - SmoothedDeltaSeconds) * 0.1;
    }

    WorstDeltaSeconds = std::max(WorstDeltaSeconds, DeltaSeconds);
    if (NowSeconds - WorstWindowStartSeconds >= 1.0)
    {
        WorstReportedSeconds = WorstDeltaSeconds;
        WorstDeltaSeconds = 0.0;
        WorstWindowStartSeconds = NowSeconds;
    }

    FrameHistoryMilliseconds[FrameHistoryNext] = DeltaSeconds * 1000.0;
    FrameHistoryNext = (FrameHistoryNext + 1) % FrameHistorySize;
    if (FrameHistoryCount < FrameHistorySize)
    {
        ++FrameHistoryCount;
    }

    const FObjectRegistry& Registry = FObjectRegistry::Get();
    FDashboardStats Stats;
    Stats.Title = "TELOS";
    Stats.Status = "RUNNING";
    Stats.FrameNumber = FrameNumber;
    Stats.Fps = SmoothedDeltaSeconds > 0.0 ? 1.0 / SmoothedDeltaSeconds : 0.0;
    Stats.FrameMilliseconds = SmoothedDeltaSeconds * 1000.0;
    Stats.WorstFrameMilliseconds = std::max(WorstReportedSeconds, WorstDeltaSeconds) * 1000.0;
    Stats.UptimeSeconds = NowSeconds - StartTimeSeconds;
    Stats.LiveObjects = Registry.GetLiveObjectCount();
    Stats.RegisteredClasses = Registry.GetRegisteredClassCount();
    Stats.LoadedModules = FModuleManager::Get().GetLoadedModuleCount();
    Stats.WorkerThreads = static_cast<int32_t>(FThreadPool::Get().GetThreadCount());

    if (EngineFrameMetrics && EngineFrameMetrics->SampleCount > 0)
    {
        const FEngineFrameTiming& Average = EngineFrameMetrics->Average;
        Stats.bHasEngineFrameMetrics = true;
        Stats.EngineFrameMetricSampleCount = EngineFrameMetrics->SampleCount;
        Stats.ApplicationPumpMilliseconds = Average.ApplicationPumpMilliseconds;
        Stats.GameplayTickMilliseconds = Average.GameplayTickMilliseconds;
        Stats.PrepareRenderMilliseconds = Average.PrepareRenderMilliseconds;
        Stats.GameFrameSubmissionMilliseconds = Average.GameFrameSubmissionMilliseconds;
        Stats.RenderQueueWaitMilliseconds = Average.RenderQueueWaitMilliseconds;
        Stats.RenderThreadWorkMilliseconds = Average.RenderThreadWorkMilliseconds;
        Stats.SceneViewportRenderMilliseconds = Average.SceneViewportRenderMilliseconds;
        Stats.SurfaceRenderMilliseconds = Average.SurfaceRenderMilliseconds;
        Stats.ResourceRetirementMilliseconds = Average.ResourceRetirementMilliseconds;
        Stats.RenderFrameLatencyMilliseconds = Average.RenderFrameLatencyMilliseconds;
        Stats.PeakRenderFrameLatencyMilliseconds =
            EngineFrameMetrics->Maximum.RenderFrameLatencyMilliseconds;
        Stats.RenderCompletionFramesPerSecond =
            EngineFrameMetrics->RenderCompletionFramesPerSecond;
    }

    std::array<double, FrameHistorySize> Ordered{};
    for (int32_t Index = 0; Index < FrameHistoryCount; ++Index)
    {
        Ordered[Index] = FrameHistoryMilliseconds[
            (FrameHistoryNext + FrameHistorySize - FrameHistoryCount + Index) % FrameHistorySize];
    }
    Stats.Telemetry = FConsoleDashboard::Get().GetTelemetry();
    FConsoleDashboard::Get().GetLogCounts(Stats.WarningCount, Stats.ErrorCount);
    Stats.FrameHistory = Ordered.data();
    Stats.FrameHistoryCount = FrameHistoryCount;

    FConsoleDashboard::Get().TryEnable();
    FConsoleDashboard::Get().Render(Stats);
}

void FEngineDiagnostics::Shutdown()
{
    FConsoleDashboard::Get().Disable();
}

class FDiagnosticsModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Diagnostics] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Diagnostics] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FDiagnosticsModule)
