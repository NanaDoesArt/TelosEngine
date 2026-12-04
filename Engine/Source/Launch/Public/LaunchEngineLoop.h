#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <memory>
#include <Engine/Engine.h>

// The engine loop. There is exactly one, and its *loop* behaviour is not configurable at
// runtime: a shipped game receives whatever arguments the player passes, so a launch switch
// that changed pacing or shutdown would be a player-facing control surface. Project identity
// (which REngine subclass boots) is read from Config/Engine.ini during PreInit; see
// PreInit() for the search order.
class FEngineLoop
{
public:
    // argc/argv are accepted because the platform entry point hands them over, and a project will
    // eventually need them (map to open, replay file). Nothing reads them today.
    int PreInit(int argc, char* argv[]);
    
    int32 Init();
    void Tick();
    ~FEngineLoop();
    
    
    void Exit();

    bool IsExitRequested() const { return bExitRequested.load(std::memory_order_relaxed); }

    // Safe from any thread. The Windows console handler runs on its own thread, and the loop
    // notices at the next frame boundary.
    void RequestExit() { bExitRequested.store(true, std::memory_order_relaxed); }

    // Frames per second the application loop paces itself to; 0 means uncapped. This is host policy, not a
    // launch option: it stays a constant until there is a settings system a project can write to.
    static constexpr double TargetFrameRate = 60;

private:
    void ThrottleFrame(double FrameStartSeconds);

    // Concrete REngine subclass named by Config/Engine.ini. Empty selects RDefaultEngine.
    std::string ConfiguredEngineClass;
    // Resolved config path, for diagnostics. Empty when no config file was found.
    std::string EngineConfigPath;

    std::atomic<bool> bExitRequested{ false };

    uint64_t FrameNumber = 0;
    double LastTickTimeSeconds = 0.0;
    FDelegateHandle EngineExitHandle;
    std::unique_ptr<class FEngineDiagnostics> Diagnostics;
};

// Locked inside Launch (no Launch_API) so Game/Editor modules cannot call it directly
extern FEngineLoop GEngineLoop;
