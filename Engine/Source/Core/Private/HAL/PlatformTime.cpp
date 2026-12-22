#include "HAL/PlatformTime.h"
#include <chrono>

namespace
{
    using FClock = std::chrono::steady_clock;
    const FClock::time_point ClockEpoch = FClock::now();
}

double FPlatformTime::Seconds()
{
    return std::chrono::duration<double>(FClock::now() - ClockEpoch).count();
}

uint64_t FPlatformTime::Nanoseconds64()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            FClock::now() - ClockEpoch).count());
}

double FPlatformTime::ToMilliseconds(uint64_t Nanoseconds)
{
    return static_cast<double>(Nanoseconds) / 1'000'000.0;
}