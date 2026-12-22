#pragma once

#include <cstdint>

// Snapshot sampled once by Launch from Core's monotonic clock.
// DeltaSeconds is the actual elapsed time since the previous application frame.
// It is deliberately not clamped or time-scaled; simulation scheduling belongs
// to the World/simulation layer.
struct FFrameTime
{
    uint64_t FrameNumber = 0;
    double TimeSeconds = 0.0;
    double DeltaSeconds = 0.0;
};
