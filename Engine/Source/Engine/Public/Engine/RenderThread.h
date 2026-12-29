#pragma once

#include "EngineAPI.h"
#include "Containers/Array.h"
#include "Delegates/Delegate.h"

#include <condition_variable>
#include <mutex>
#include <thread>
#include <type_traits>

// A dedicated ordered execution context owned by Engine. The Game Thread submits
// renderer/Surface work; commands execute serially here until the renderer grows
// parallel preparation and a separate RHI submission stage.
class Engine_API FRenderThread
{
public:
    // Commands can originate in other modules. TDelegate pins the binding module
    // until the callable has been destroyed on the Render Thread.
    using FCommand = TDelegate<void()>;

    FRenderThread() = default;
    ~FRenderThread();

    FRenderThread(const FRenderThread&) = delete;
    FRenderThread& operator=(const FRenderThread&) = delete;

    bool Start();
    void Stop();

    bool Enqueue(FCommand Command);

    template <typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, FCommand>)
    bool Enqueue(Functor&& InCommand)
    {
        FCommand Command;
        Command.BindLambda(eastl::forward<Functor>(InCommand));
        return Enqueue(eastl::move(Command));
    }

    // Establishes an ordering barrier and propagates exceptions back to the caller.
    // This is deliberately synchronous for the first migration step: it prevents
    // Game Thread mutations while the Render Thread consumes the current frame snapshot.
    bool ExecuteSync(FCommand Command);

    template <typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, FCommand>)
    bool ExecuteSync(Functor&& InCommand)
    {
        FCommand Command;
        Command.BindLambda(eastl::forward<Functor>(InCommand));
        return ExecuteSync(eastl::move(Command));
    }
    bool Flush();

    bool IsRunning() const;
    bool IsCurrentThread() const;

private:
    void Run();

    mutable std::mutex Mutex;
    std::condition_variable WakeCondition;
    std::condition_variable StartupCondition;
    TArray<FCommand> PendingCommands;
    // Render-thread-owned batch storage; reuse capacity after each swap.
    TArray<FCommand> CommandsToRun;
    std::thread Thread;
    bool bStartupComplete = false;
    bool bRunning = false;
    bool bStopRequested = false;
};
