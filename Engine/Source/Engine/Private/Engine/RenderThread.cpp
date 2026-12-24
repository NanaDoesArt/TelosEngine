#include "Engine/RenderThread.h"

#include "Async/ThreadContext.h"
#include "Logging/Log.h"
#include "Templates/SmartPointer.h"

#include <exception>
#include <future>
#include <utility>

FRenderThread::~FRenderThread()
{
    Stop();
}

bool FRenderThread::Start()
{
    {
        std::lock_guard<std::mutex> Lock(Mutex);
        if (bRunning)
            return true;
        if (Thread.joinable())
            return false;

        bStopRequested = false;
        bStartupComplete = false;
        Thread = std::thread(&FRenderThread::Run, this);
    }

    std::unique_lock<std::mutex> Lock(Mutex);
    StartupCondition.wait(Lock, [this]()
    {
        return bStartupComplete;
    });
    return bRunning;
}

void FRenderThread::Stop()
{
    {
        std::lock_guard<std::mutex> Lock(Mutex);
        if (!Thread.joinable())
            return;

        if (IsCurrentThread())
        {
            TELOS_LOG(LogCore, Fatal,
                "[RenderThread] Stop() cannot join the Render Thread from itself.");
            return;
        }

        bStopRequested = true;
    }

    WakeCondition.notify_all();
    Thread.join();

    std::lock_guard<std::mutex> Lock(Mutex);
    PendingCommands.Empty();
    bRunning = false;
    bStartupComplete = false;
    bStopRequested = false;
}

bool FRenderThread::Enqueue(FCommand Command)
{
    if (!Command.IsBound())
        return false;

    {
        std::lock_guard<std::mutex> Lock(Mutex);
        if (!bRunning || bStopRequested)
            return false;
        PendingCommands.Add(eastl::move(Command));
    }

    WakeCondition.notify_one();
    return true;
}

bool FRenderThread::ExecuteSync(FCommand Command)
{
    if (!Command.IsBound())
        return false;

    if (IsCurrentThread())
    {
        Command.Execute();
        return true;
    }

    TSharedPtr<std::promise<void>> Completion = MakeShared<std::promise<void>>();
    std::future<void> Result = Completion->get_future();
    FCommand QueuedCommand;
    QueuedCommand.BindLambda([Command = eastl::move(Command), Completion]() mutable
    {
        try
        {
            Command.Execute();
            Completion->set_value();
        }
        catch (...)
        {
            Completion->set_exception(std::current_exception());
        }
    });
    if (!Enqueue(eastl::move(QueuedCommand)))
    {
        return false;
    }

    try
    {
        Result.get();
        return true;
    }
    catch (const std::exception& Error)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderThread] Synchronous command failed: {}.", Error.what());
    }
    catch (...)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderThread] Synchronous command failed with an unknown exception.");
    }
    return false;
}

bool FRenderThread::Flush()
{
    return ExecuteSync([]() {});
}

bool FRenderThread::IsRunning() const
{
    std::lock_guard<std::mutex> Lock(Mutex);
    return bRunning && !bStopRequested;
}

bool FRenderThread::IsCurrentThread() const
{
    return FThreadContext::IsRenderThread();
}

void FRenderThread::Run()
{
    FThreadContext::BindCurrentThread(EThreadRole::Render);

    {
        std::lock_guard<std::mutex> Lock(Mutex);
        bRunning = true;
        bStartupComplete = true;
    }
    StartupCondition.notify_one();

    for (;;)
    {
        {
            std::unique_lock<std::mutex> Lock(Mutex);
            WakeCondition.wait(Lock, [this]()
            {
                return bStopRequested || !PendingCommands.IsEmpty();
            });

            if (PendingCommands.IsEmpty() && bStopRequested)
                break;

            // Swap an ordered batch out while holding the lock. Commands enqueued
            // during execution are handled by the next pass without front erases.
            CommandsToRun.Swap(PendingCommands);
        }

        for (FCommand& Command : CommandsToRun)
        {
            try
            {
                if (Command.IsBound())
                    Command.Execute();
            }
            catch (const std::exception& Error)
            {
                TELOS_LOG(LogCore, Error,
                    "[RenderThread] Command raised an exception: {}.", Error.what());
            }
            catch (...)
            {
                TELOS_LOG(LogCore, Error,
                    "[RenderThread] Command raised an unknown exception.");
            }
        }

        // Release captured callables on the Render Thread, while retaining the
        // array's allocation for the next ordered batch.
        CommandsToRun.Empty();
    }

    FThreadContext::BindCurrentThread(EThreadRole::Unknown);
}
