#pragma once

class FFramePacer
{
public:
    explicit FFramePacer(double TargetFrameRate = 0.0);

    void SetTargetFrameRate(double FramesPerSecond);
    void Reset(double NowSeconds);
    // FirstFrameStartSeconds seeds the deadline only if Reset() has not already done so.
    void Pace(double FirstFrameStartSeconds);

    double GetTargetFrameRate() const { return TargetFrameRate; }

private:
    double TargetFrameRate = 0.0;
    double FrameIntervalSeconds = 0.0;
    double NextFrameDeadlineSeconds = 0.0;
};
