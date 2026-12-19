#pragma once

#include "EngineAPI.h"

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

// A dedicated ordered execution context owned by Engine. The Game Thread submits
// renderer/Surface work; commands execute serially here until the renderer grows
// parallel preparation and a separate RHI submission stage.
class Engine_API FRenderThread
{
public:
    using FCommand = std::function<void()>;

    FRenderThread() = default;
    ~FRenderThread();

    FRenderThread(const FRenderThread&) = delete;
    FRenderThread& operator=(const FRenderThread&) = delete;

    bool Start();
    void Stop();

    bool Enqueue(FCommand Command);

    // Establishes an ordering barrier and propagates exceptions back to the caller.
    // This is deliberately synchronous for the first migration step: it prevents
    // Game Thread mutations while the Render Thread consumes the current frame snapshot.
    bool ExecuteSync(FCommand Command);
    bool Flush();

    bool IsRunning() const;
    bool IsCurrentThread() const;

private:
    void Run();

    mutable std::mutex Mutex;
    std::condition_variable WakeCondition;
    std::condition_variable StartupCondition;
    std::deque<FCommand> PendingCommands;
    std::thread Thread;
    std::thread::id ThreadID;
    bool bStartupComplete = false;
    bool bRunning = false;
    bool bStopRequested = false;
};
