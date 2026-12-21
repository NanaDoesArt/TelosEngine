#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include <Engine/Engine.h>

class FEngineDiagnostics;
class FFramePacer;

// Owns the process-level lifecycle and application frame cadence. Simulation scheduling
// belongs to the world layer, not this host loop.
class FEngineLoop
{
public:
    // Initialize process services before loading runtime modules.
    int PreInit(int argc, char* argv[]);
    int32 Init();
    void Start();
    void Tick();
    void Shutdown();

    ~FEngineLoop();

    bool IsExitRequested() const
    {
        return bExitRequested.load(std::memory_order_relaxed);
    }

    int GetExitCode() const { return ExitCode.load(std::memory_order_relaxed); }

    // Safe from any thread. Preserve the first non-zero failure status while
    // platform shutdown handlers and engine events only signal the loop to stop.
    void RequestExit(int32 RequestedExitCode = 0)
    {
        if (RequestedExitCode != 0)
        {
            int ExpectedExitCode = 0;
            ExitCode.compare_exchange_strong(
                ExpectedExitCode, RequestedExitCode, std::memory_order_relaxed);
        }
        bExitRequested.store(true, std::memory_order_relaxed);
    }

    double TargetFrameRate = 0.0;

private:
    enum class EState : uint8_t
    {
        Uninitialized,
        PreInitialized,
        Initialized,
        Shutdown
    };

    std::string ConfiguredEngineClass;
    int ArgumentCount = 0;
    char** Arguments = nullptr;

    std::atomic<bool> bExitRequested{ false };
    EState State = EState::Uninitialized;
    bool bThreadPoolStarted = false;
    bool bObjectRegistryBound = false;

    uint64_t FrameNumber = 0;
    double LastTickTimeSeconds = 0.0;
    std::atomic<int> ExitCode{ 0 };

    FDelegateHandle EngineExitHandle;
    std::unique_ptr<FEngineDiagnostics> Diagnostics;
    std::unique_ptr<FFramePacer> FramePacer;
};

extern FEngineLoop GEngineLoop;
