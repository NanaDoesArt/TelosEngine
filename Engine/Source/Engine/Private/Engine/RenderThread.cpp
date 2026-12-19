#include "Engine/RenderThread.h"

#include "Async/ThreadContext.h"
#include "Logging/Log.h"

#include <exception>
#include <future>
#include <memory>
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

        if (std::this_thread::get_id() == ThreadID)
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
    PendingCommands.clear();
    ThreadID = std::thread::id();
    bRunning = false;
    bStartupComplete = false;
    bStopRequested = false;
}

bool FRenderThread::Enqueue(FCommand Command)
{
    if (!Command)
        return false;

    {
        std::lock_guard<std::mutex> Lock(Mutex);
        if (!bRunning || bStopRequested)
            return false;
        PendingCommands.emplace_back(std::move(Command));
    }

    WakeCondition.notify_one();
    return true;
}

bool FRenderThread::ExecuteSync(FCommand Command)
{
    if (!Command)
        return false;

    if (IsCurrentThread())
    {
        Command();
        return true;
    }

    const auto Completion = std::make_shared<std::promise<void>>();
    std::future<void> Result = Completion->get_future();
    if (!Enqueue([Command = std::move(Command), Completion]() mutable
    {
        try
        {
            Command();
            Completion->set_value();
        }
        catch (...)
        {
            Completion->set_exception(std::current_exception());
        }
    }))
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
        ThreadID = std::this_thread::get_id();
        bRunning = true;
        bStartupComplete = true;
    }
    StartupCondition.notify_one();

    for (;;)
    {
        FCommand Command;
        {
            std::unique_lock<std::mutex> Lock(Mutex);
            WakeCondition.wait(Lock, [this]()
            {
                return bStopRequested || !PendingCommands.empty();
            });

            if (PendingCommands.empty() && bStopRequested)
                break;

            Command = std::move(PendingCommands.front());
            PendingCommands.pop_front();
        }

        try
        {
            Command();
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

    FThreadContext::BindCurrentThread(EThreadRole::Unknown);
}
