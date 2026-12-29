#pragma once
#include "Core.h"
#include <cstdint>

struct Core_API FPlatformTime
{
    // Monotonic seconds since a process-local epoch. Never use for calendar time.
    static double Seconds();
    static uint64_t Nanoseconds64();
    static double ToMilliseconds(uint64_t Nanoseconds);
};