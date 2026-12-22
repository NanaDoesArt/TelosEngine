#pragma once

#include <cstdint>

// CPU-side time spent in each stage of an engine frame, measured in milliseconds.
// These are CPU timings; they do not represent GPU execution duration.
struct FEngineFrameTiming
{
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
};

// Published aggregate over the most recently completed metrics window.
struct FEngineFrameMetrics
{
    uint32_t SampleCount = 0;
    FEngineFrameTiming Average;
    FEngineFrameTiming Maximum;
    double RenderCompletionFramesPerSecond = 0.0;
};
