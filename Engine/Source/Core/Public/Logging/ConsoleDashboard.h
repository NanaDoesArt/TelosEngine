#pragma once
#include "CoreAPI.h"
#include "Logging/Log.h"
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

// Sampled render telemetry is published from the Render/RHI threads and copied by
// the game-thread diagnostics tick. These are CPU-side timings, not GPU execution times.
struct FDashboardRendererTelemetry
{
    uint64_t Sample = 0;
    uint32_t ScenePrimitives = 0;
    uint32_t VisiblePrimitives = 0;
    uint32_t ResolvedPrograms = 0;
    uint32_t ReorderablePrimitives = 0;
    uint32_t OrderedPrimitives = 0;
    uint32_t DrawPackets = 0;
    uint32_t ValidDrawPackets = 0;
    uint32_t InstancedPackets = 0;
    uint32_t DrawInstances = 0;
    uint32_t ProgramCacheEntries = 0;
    double GatherMilliseconds = 0.0;
    double ResolveMilliseconds = 0.0;
    double SortMilliseconds = 0.0;
    double PassSetupMilliseconds = 0.0;
    double PacketBuildMilliseconds = 0.0;
    double EmitMilliseconds = 0.0;
    double PassEndMilliseconds = 0.0;
    double TotalMilliseconds = 0.0;
};

struct FDashboardRenderPassTelemetry
{
    char Name[48]{};
    bool bWindowPass = false;
    bool bSucceeded = false;
    uint32_t BindingSetCreates = 0;
    double FenceWaitMilliseconds = 0.0;
    double BindingCacheResetMilliseconds = 0.0;
    double FramebufferCreateMilliseconds = 0.0;
    double BindingSetCreateMilliseconds = 0.0;
    double QueueSubmitMilliseconds = 0.0;
    double PresentMilliseconds = 0.0;
    double TotalMilliseconds = 0.0;
};

struct FDashboardWindowTelemetry
{
    uint64_t Frame = 0;
    double FenceWaitMilliseconds = 0.0;
    double AcquireMilliseconds = 0.0;
    double TotalMilliseconds = 0.0;
};

struct FDashboardRHIFenceTelemetry
{
    uint64_t Sample = 0;
    uint64_t Value = 0;
    uint64_t CompletedBeforeWait = 0;
    uint64_t TimeoutNanoseconds = 0;
    uint64_t DeferredExamined = 0;
    uint64_t DeferredDestroyed = 0;
    uint32_t FenceType = 0;
    uint32_t CollectionCalls = 0;
    uint32_t Result = 0;
    bool bNativeWait = false;
    double NativeWaitMilliseconds = 0.0;
    double CollectionMutexWaitMilliseconds = 0.0;
    double CollectionMilliseconds = 0.0;
    double TotalMilliseconds = 0.0;
};

struct FDashboardRHIAcquireTelemetry
{
    uint64_t Frame = 0;
    uint32_t ImageIndex = 0;
    double SemaphoreRetirementWaitMilliseconds = 0.0;
    double AcquireTextureMilliseconds = 0.0;
    double TotalMilliseconds = 0.0;
};

struct FDashboardRHIPresentTelemetry
{
    uint64_t PresentId = 0;
    uint32_t GraphicsAPI = 0;
    uint32_t Result = 0;
    bool bVSync = false;
    bool bAllowTearing = false;
    double ReleaseSubmitMilliseconds = 0.0;
    double QueuePresentMilliseconds = 0.0;
};

struct FDashboardTelemetry
{
    bool bHasRenderer = false;
    FDashboardRendererTelemetry Renderer;
    bool bHasOffscreenPass = false;
    FDashboardRenderPassTelemetry OffscreenPass;
    bool bHasWindowPass = false;
    FDashboardRenderPassTelemetry WindowPass;
    bool bHasWindow = false;
    FDashboardWindowTelemetry Window;
    bool bHasRHIFence = false;
    FDashboardRHIFenceTelemetry RHIFence;
    bool bHasRHIAcquire = false;
    FDashboardRHIAcquireTelemetry RHIAcquire;
    bool bHasRHIPresent = false;
    FDashboardRHIPresentTelemetry RHIPresent;
};

// Everything the console header shows. Filled by whoever owns the frame loop; the dashboard only
// formats it, so this stays a view with no dependency on the object registry or the module manager.
struct FDashboardStats
{
    const char* Title = "TELOS";
    const char* Status = "";

    uint64_t FrameNumber = 0;
    double Fps = 0.0;
    double FrameMilliseconds = 0.0;
    double WorstFrameMilliseconds = 0.0;
    double UptimeSeconds = 0.0;

    // Latest published engine CPU timings, averaged over the engine metrics window.
    bool bHasEngineFrameMetrics = false;
    uint32_t EngineFrameMetricSampleCount = 0;
    double ApplicationPumpMilliseconds = 0.0;
    double GameplayTickMilliseconds = 0.0;
    double PrepareRenderMilliseconds = 0.0;
    double GameFrameSubmissionMilliseconds = 0.0;
    double RenderQueueWaitMilliseconds = 0.0;
    double RenderThreadWorkMilliseconds = 0.0;
    double SceneViewportRenderMilliseconds = 0.0;
    double SurfaceRenderMilliseconds = 0.0;
    double ResourceRetirementMilliseconds = 0.0;
    double RenderFrameLatencyMilliseconds = 0.0;
    double PeakRenderFrameLatencyMilliseconds = 0.0;
    double RenderCompletionFramesPerSecond = 0.0;

    int32_t LiveObjects = 0;
    uint64_t WarningCount = 0;
    uint64_t ErrorCount = 0;
    int32_t RegisteredClasses = 0;
    int32_t LoadedModules = 0;
    int32_t WorkerThreads = 0;

    FDashboardTelemetry Telemetry;

    // Optional frame time history, oldest first, in milliseconds. Shown as a graph.
    const double* FrameHistory = nullptr;
    int32_t FrameHistoryCount = 0;
};

// A fixed console panel: ASCII art and live engine stats at the top, a scrolling log tail below.
//
// While enabled the dashboard owns the console: no other code may print, and the regular console
// sink is detached from the logger. Everything is still written to the log file either way.
//
// Threading: Push() may be called from any thread (it is the log sink). TryEnable(), Render() and
// Disable() must be called from the thread that owns the console - the game thread.
class Core_API FConsoleDashboard
{
public:
    static FConsoleDashboard& Get();

    // Returns false when stdout is not an interactive ANSI terminal, or the window is too small.
    // Safe to call repeatedly: once enabled it short-circuits.
    bool TryEnable();
    void Disable();
    bool IsEnabled() const { return bEnabled; }

    // Redraws at most MaxRenderHz, and only the rows that actually changed.
    void Render(const FDashboardStats& Stats);

    // Lock-free from the caller's perspective: publishers may be Render/RHI threads;
    // the dashboard snapshots the most recent sample on the game thread.
    void PublishRendererTelemetry(const FDashboardRendererTelemetry& Metrics);
    void PublishRenderPassTelemetry(const FDashboardRenderPassTelemetry& Metrics);
    void PublishWindowTelemetry(const FDashboardWindowTelemetry& Metrics);
    void PublishRHIFenceTelemetry(const FDashboardRHIFenceTelemetry& Metrics);
    void PublishRHIAcquireTelemetry(const FDashboardRHIAcquireTelemetry& Metrics);
    void PublishRHIPresentTelemetry(const FDashboardRHIPresentTelemetry& Metrics);
    FDashboardTelemetry GetTelemetry() const;
    void GetLogCounts(uint64_t& OutWarnings, uint64_t& OutErrors) const;

    // Appends one already-formatted log line (e.g. "[Core] ...message"). Never writes to the
    // console itself, so it is also safe when the dashboard is disabled.
    void Push(ELogVerbosity Verbosity, std::string_view Text);

private:
    FConsoleDashboard();

    struct FLogLine
    {
        ELogVerbosity Verbosity = ELogVerbosity::Info;
        std::string Time;   // HH:MM:SS.mmm
        std::string Text;
    };

    static constexpr uint32_t LineCapacity = 512;
    static constexpr int32_t MaxStoredLineLength = 400;
    static constexpr double MaxRenderHz = 20.0;
    static constexpr int32_t MinWidth = 60;
    static constexpr int32_t MinHeight = 12;

    // Ring buffer: the log tail is kept even before the dashboard is enabled, so enabling it
    // mid-run still shows the startup log.
    mutable std::mutex LineMutex;
    mutable std::mutex TelemetryMutex;
    FDashboardTelemetry Telemetry;
    std::vector<FLogLine> Lines;
    uint32_t NextLine = 0;
    uint32_t LineCount = 0;
    uint64_t WarningCount = 0;
    uint64_t ErrorCount = 0;

    bool bEnabled = false;
    bool bHasRendered = false;
    double LastRenderTime = 0.0;
    int32_t LastWidth = 0;
    int32_t LastHeight = 0;
    std::vector<std::string> RowCache;
};