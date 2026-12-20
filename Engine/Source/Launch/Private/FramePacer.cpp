#include "FramePacer.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <cmath>

FFramePacer::FFramePacer(double InTargetFrameRate)
{
    SetTargetFrameRate(InTargetFrameRate);
}

void FFramePacer::SetTargetFrameRate(double FramesPerSecond)
{
    TargetFrameRate = std::isfinite(FramesPerSecond)
        ? std::max(0.0, FramesPerSecond)
        : 0.0;
    FrameIntervalSeconds = TargetFrameRate > 0.0 ? 1.0 / TargetFrameRate : 0.0;
    NextFrameDeadlineSeconds = 0.0;
}

void FFramePacer::Reset(double NowSeconds)
{
    NextFrameDeadlineSeconds = FrameIntervalSeconds > 0.0
        ? NowSeconds + FrameIntervalSeconds
        : 0.0;
}

void FFramePacer::Pace(double FirstFrameStartSeconds)
{
    if (FrameIntervalSeconds <= 0.0)
    {
        return;
    }

    if (NextFrameDeadlineSeconds <= 0.0)
    {
        NextFrameDeadlineSeconds = FirstFrameStartSeconds + FrameIntervalSeconds;
    }

    double RemainingSeconds = NextFrameDeadlineSeconds - FPlatformTime::Seconds();
    if (RemainingSeconds > 0.0)
    {
        FPlatformProcess::SleepSeconds(RemainingSeconds);
    }

    // Keep the cadence anchored to the original deadline rather than accumulating the
    // execution and sleep error from every frame. If we missed one or more deadlines,
    // skip those slots instead of trying to "catch up" with a burst of frames.
    const double NowSeconds = FPlatformTime::Seconds();
    if (NowSeconds >= NextFrameDeadlineSeconds)
    {
        const double MissedIntervals =
            std::floor((NowSeconds - NextFrameDeadlineSeconds) / FrameIntervalSeconds) + 1.0;
        NextFrameDeadlineSeconds += MissedIntervals * FrameIntervalSeconds;
    }
}
