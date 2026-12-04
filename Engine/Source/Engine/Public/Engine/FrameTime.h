#pragma once

#include <cstdint>

// Describes one application/engine frame. RealDeltaSeconds preserves elapsed wall time;
// DeltaSeconds is the bounded delta currently passed to engine-level tick work.
struct FFrameTime
{
    uint64_t FrameNumber = 0;
    double RealTimeSeconds = 0.0;
    double RealDeltaSeconds = 0.0;
    double DeltaSeconds = 0.0;
};
