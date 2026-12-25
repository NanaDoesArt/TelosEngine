#include "RenderCore/RenderDevice.h"
#include "RenderCore/GPUResources.h"

#include "Async/ThreadContext.h"
#include "Logging/Log.h"
#include "RHI/RHIDevice.h"
#include "Containers/Array.h"

#include <condition_variable>
#include <type_traits>
#include <exception>
#include <future>
#include <mutex>
#include <thread>
#include <limits>
#include <utility>

class FRHISubmissionThread
{
public:
    using FCommand = TDelegate<bool()>;

    ~FRHISubmissionThread()
    {
        Stop();
    }

    bool Start()
    {
        {
            std::lock_guard<std::mutex> Lock(Mutex);
            if (bRunning)
                return true;
            if (Thread.joinable())
                return false;
            bStopRequested = false;
            bStartupComplete = false;
            Thread = std::thread(&FRHISubmissionThread::Run, this);
        }

        std::unique_lock<std::mutex> Lock(Mutex);
        StartupCondition.wait(Lock, [this]() { return bStartupComplete; });
        return bRunning;
    }

    void Stop()
    {
        {
            std::lock_guard<std::mutex> Lock(Mutex);
            if (!Thread.joinable())
                return;
            if (FThreadContext::IsRHIThread())
            {
                TELOS_LOG(LogCore, Fatal, "[RHIThread] Stop() cannot join the RHI Thread from itself.");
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

    bool ExecuteSync(FCommand Command)
    {
        if (!Command.IsBound())
            return false;
        if (FThreadContext::IsRHIThread())
            return Command.Execute();

        TSharedPtr<std::promise<bool>> Completion = MakeShared<std::promise<bool>>();
        std::future<bool> Result = Completion->get_future();
        FCommand QueuedCommand;
        QueuedCommand.BindLambda([Command = eastl::move(Command), Completion]() mutable
        {
            try
            {
                Completion->set_value(Command.Execute());
            }
            catch (...)
            {
                Completion->set_exception(std::current_exception());
            }
            return true;
        });
        {
            std::lock_guard<std::mutex> Lock(Mutex);
            if (!bRunning || bStopRequested)
                return false;

            PendingCommands.Add(eastl::move(QueuedCommand));
        }
        WakeCondition.notify_one();

        try
        {
            return Result.get();
        }
        catch (const std::exception& Error)
        {
            TELOS_LOG(LogCore, Error, "[RHIThread] Synchronous submission failed: {}.", Error.what());
        }
        catch (...)
        {
            TELOS_LOG(LogCore, Error, "[RHIThread] Synchronous submission failed with an unknown exception.");
        }
        return false;
    }

    template <typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, FCommand>)
    bool ExecuteSync(Functor&& InCommand)
    {
        FCommand Command;
        Command.BindLambda(eastl::forward<Functor>(InCommand));
        return ExecuteSync(eastl::move(Command));
    }

private:
    void Run()
    {
        FThreadContext::BindCurrentThread(EThreadRole::RHI);
        {
            std::lock_guard<std::mutex> Lock(Mutex);
            bRunning = true;
            bStartupComplete = true;
        }
        StartupCondition.notify_one();

        for (;;)
        {
            TArray<FCommand> CommandsToRun;
            {
                std::unique_lock<std::mutex> Lock(Mutex);
                WakeCondition.wait(Lock, [this]()
                {
                    return bStopRequested || !PendingCommands.IsEmpty();
                });
                if (PendingCommands.IsEmpty() && bStopRequested)
                    break;
                CommandsToRun.Swap(PendingCommands);
            }

            for (FCommand& Command : CommandsToRun)
            {
                try
                {
                    if (Command.IsBound())
                        (void)Command.Execute();
                }
                catch (const std::exception& Error)
                {
                    TELOS_LOG(LogCore, Error, "[RHIThread] Submission command raised an exception: {}.", Error.what());
                }
                catch (...)
                {
                    TELOS_LOG(LogCore, Error, "[RHIThread] Submission command raised an unknown exception.");
                }
            }
        }
        FThreadContext::BindCurrentThread(EThreadRole::Unknown);
    }

    std::mutex Mutex;
    std::condition_variable WakeCondition;
    std::condition_variable StartupCondition;
    TArray<FCommand> PendingCommands;
    std::thread Thread;
    bool bRunning = false;
    bool bStartupComplete = false;
    bool bStopRequested = false;
};

namespace
{
    ERHIGraphicsAPI ToRHIGraphicsAPI(ERenderGraphicsAPI API)
    {
        switch (API)
        {
        case ERenderGraphicsAPI::Vulkan: return ERHIGraphicsAPI::Vulkan;
        case ERenderGraphicsAPI::Direct3D11: return ERHIGraphicsAPI::Direct3D11;
        case ERenderGraphicsAPI::Direct3D12: return ERHIGraphicsAPI::Direct3D12;
        case ERenderGraphicsAPI::Metal: return ERHIGraphicsAPI::Metal;
        case ERenderGraphicsAPI::OpenGL: return ERHIGraphicsAPI::OpenGL;
        case ERenderGraphicsAPI::OpenGLES: return ERHIGraphicsAPI::OpenGLES;
        case ERenderGraphicsAPI::Default:
        default: return ERHIGraphicsAPI::Default;
        }
    }

    ERenderGraphicsAPI FromRHIGraphicsAPI(ERHIGraphicsAPI API)
    {
        switch (API)
        {
        case ERHIGraphicsAPI::Vulkan: return ERenderGraphicsAPI::Vulkan;
        case ERHIGraphicsAPI::Direct3D11: return ERenderGraphicsAPI::Direct3D11;
        case ERHIGraphicsAPI::Direct3D12: return ERenderGraphicsAPI::Direct3D12;
        case ERHIGraphicsAPI::Metal: return ERenderGraphicsAPI::Metal;
        case ERHIGraphicsAPI::OpenGL: return ERenderGraphicsAPI::OpenGL;
        case ERHIGraphicsAPI::OpenGLES: return ERenderGraphicsAPI::OpenGLES;
        case ERHIGraphicsAPI::Default:
        default: return ERenderGraphicsAPI::Default;
        }
    }
}

FRenderDevice::FRenderDevice() = default;

FRenderDevice::~FRenderDevice()
{
    Shutdown();
}

bool FRenderDevice::Initialize(const FRenderDeviceDesc& Desc)
{
    Shutdown();
    FRHIDeviceDesc RHIDesc;
    RHIDesc.GraphicsAPI = ToRHIGraphicsAPI(Desc.GraphicsAPI);
    RHIDesc.AdapterIndex = Desc.AdapterIndex;
    RHIDesc.bEnableDebug = Desc.bEnableDebug;
    RHIDesc.bVSync = Desc.bVSync;
    RHIDesc.bPreferHighPerformance = Desc.bPreferHighPerformance;
    Device = CreateRHIDevice(RHIDesc);
    if (!IsInitialized())
        return false;

    if (Device->SupportsDedicatedQueueSubmissionThread())
    {
        SubmissionThread = MakeUnique<FRHISubmissionThread>();
        if (!SubmissionThread->Start())
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Backend '{}' advertised dedicated queue submission, "
                "but the RHI Thread could not start. Falling back to Render Thread submission.",
                Device->GetBackendName());
            SubmissionThread.Reset();
        }
    }

    const bool bRetirementFenceCreated = ExecuteRHICommand([this]()
    {
        GraphicsRetirementFence = Device->CreateFence();
        return GraphicsRetirementFence.IsValid();
    });
    if (!bRetirementFenceCreated)
    {
        GraphicsRetirementFence.Reset();
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Failed to create graphics retirement timeline; deferred scene resources "
            "will use the conservative synchronization fallback.");
    }
    LastGraphicsRetirementValue = 0;
    return true;
}

void FRenderDevice::Shutdown()
{
    if (!Device.IsValid())
    {
        if (GeometryBufferPool.IsValid())
            GeometryBufferPool->Shutdown();
        GeometryBufferPool.Reset();
        GraphicsRetirementFence.Reset();
        LastGraphicsRetirementValue = 0;
        if (SubmissionThread.IsValid())
        {
            SubmissionThread->Stop();
            SubmissionThread.Reset();
        }
        return;
    }

    auto ShutdownDevice = [this]()
    {
        if (Device.IsValid())
        {
            if (Device->IsInitialized())
                Device->WaitIdle();

            // Geometry ranges are only reclaimed after frame owners have been
            // released. At shutdown, idle the device before destroying the pages.
            if (GeometryBufferPool.IsValid())
                GeometryBufferPool->Shutdown();
            GeometryBufferPool.Reset();

            // The fence is an RHI object whose destructor calls the live
            // device interface. Release it before destroying the native device.
            GraphicsRetirementFence.Reset();
            LastGraphicsRetirementValue = 0;

            if (Device->IsInitialized())
                Device->Shutdown();
        }
        else
        {
            GraphicsRetirementFence.Reset();
            LastGraphicsRetirementValue = 0;
        }

        Device.Reset();
        return true;
    };

    if (SubmissionThread.IsValid())
    {
        if (!SubmissionThread->ExecuteSync(ShutdownDevice))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderCore] RHI Thread shutdown dispatch failed; falling back to caller-thread shutdown.");
            ShutdownDevice();
        }
        SubmissionThread->Stop();
        SubmissionThread.Reset();
    }
    else
    {
        ShutdownDevice();
    }
}

void FRenderDevice::WaitIdle()
{
    if (!Device.IsValid() || !Device->IsInitialized())
        return;

    ExecuteRHICommand([this]()
    {
        if (Device.IsValid() && Device->IsInitialized())
            Device->WaitIdle();
        return true;
    });
}

bool FRenderDevice::ExecuteRHICommand(FExecuteRHICommand Command)
{
    if (!Command.IsBound())
        return false;
    if (SubmissionThread.IsValid())
        return SubmissionThread->ExecuteSync(eastl::move(Command));
    return Command.Execute();
}

bool FRenderDevice::ExecuteRHICommand(FExecuteRHICommandWithDevice Command)
{
    if (!Command.IsBound())
        return false;

    FExecuteRHICommand WrappedCommand;
    WrappedCommand.BindLambda([this, Command = eastl::move(Command)]() mutable
    {
        return Device.IsValid() && Device->IsInitialized() && Command.Execute(*Device);
    });
    return ExecuteRHICommand(eastl::move(WrappedCommand));
}

bool FRenderDevice::IsInitialized() const
{
    return Device.IsValid() && Device->IsInitialized();
}

FRHIDeviceCapabilities FRenderDevice::GetCapabilities() const
{
    return Device.IsValid() ? Device->GetCapabilities() : FRHIDeviceCapabilities{};
}

ERenderGraphicsAPI FRenderDevice::GetGraphicsAPI() const
{
    return IsInitialized() ? FromRHIGraphicsAPI(Device->GetGraphicsAPI())
        : ERenderGraphicsAPI::Default;
}

uint64_t FRenderDevice::GetNextGraphicsRetirementValue() const
{
    const uint64_t LastValue = LastGraphicsRetirementValue.load(std::memory_order_relaxed);
    return LastValue == std::numeric_limits<uint64_t>::max() ? 0 : LastValue + 1;
}

void FRenderDevice::CommitGraphicsRetirementValue(uint64_t Value)
{
    uint64_t LastValue = LastGraphicsRetirementValue.load(std::memory_order_relaxed);
    while (Value > LastValue
        && !LastGraphicsRetirementValue.compare_exchange_weak(
            LastValue, Value, std::memory_order_release, std::memory_order_relaxed))
    {
    }
}

IRHIDevice* FRenderDevice::GetRHI() const
{
    return Device.Get();
}
