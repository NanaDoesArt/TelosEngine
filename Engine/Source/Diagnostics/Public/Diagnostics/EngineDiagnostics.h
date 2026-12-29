#pragma once
#include "DiagnosticsAPI.h"
#include <cstdint>

struct FEngineFrameMetrics;

class Diagnostics_API FEngineDiagnostics
{
public:
    void BeginSession(double StartTimeSeconds);
    void Tick(uint64_t FrameNumber, double DeltaSeconds, double NowSeconds,
        const FEngineFrameMetrics* EngineFrameMetrics);
    void Shutdown();

private:
    static constexpr int32_t FrameHistorySize = 64;
    double StartTimeSeconds = 0.0;
    double SmoothedDeltaSeconds = 0.0;
    double WorstDeltaSeconds = 0.0;
    double WorstWindowStartSeconds = 0.0;
    double WorstReportedSeconds = 0.0;
    double FrameHistoryMilliseconds[FrameHistorySize]{};
    int32_t FrameHistoryCount = 0;
    int32_t FrameHistoryNext = 0;
};
