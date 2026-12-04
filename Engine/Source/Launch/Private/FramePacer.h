#pragma once

class FFramePacer
{
public:
    explicit FFramePacer(double TargetFrameRate = 0.0);

    void SetTargetFrameRate(double FramesPerSecond);
    void Reset(double NowSeconds);
    void Pace(double FrameStartSeconds);

    double GetTargetFrameRate() const { return TargetFrameRate; }

private:
    double TargetFrameRate = 0.0;
    double FrameIntervalSeconds = 0.0;
    double NextFrameDeadlineSeconds = 0.0;
};
