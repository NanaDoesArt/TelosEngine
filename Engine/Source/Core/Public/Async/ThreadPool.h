#pragma once
#include "CoreAPI.h"
#include "HAL/ThreadSafe.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"
#include <cstdint>
#include <thread>

DECLARE_DELEGATE(FAsyncTaskDelegate)

class Core_API FThreadPool
{
    public:
    enum class EPoolState : uint8_t
    {
        Stopped,
        Running,
        Stopping
    };

    static FThreadPool& Get();

    // Must be called from the owning (Main/Launch) thread.
    void Init(uint32_t NumThreads = 0);

    // Must be called from the owning (Main/Launch) thread. The implementation enforces
    // this with Fatal logging, whose contract is to terminate the process; preserve that
    // termination behavior if the logging backend is ever replaced.
    // Transitions Running -> Stopping, drains all workers outside the lock, then sets Stopped.
    void Shutdown();

    // Returns false unless State == Running
    template <typename TaskType>
    bool Submit(TaskType&& Task)
    {
        const FString OwnerModule(TELOS_CURRENT_MODULE_NAME);
        FModuleLease Lease;
        const bool bHostOwned = OwnerModule == FString("UnknownModule");
#if !defined(TELOS_MODULE_LIFETIME_POLICY_VALUE) || TELOS_MODULE_LIFETIME_POLICY_VALUE != 1
        if (!bHostOwned)
        {
            Lease = FModuleLease(OwnerModule);
            if (!Lease.IsValid())
                return false;
        }
#endif
        return SubmitLeased(FAsyncTaskDelegate(eastl::forward<TaskType>(Task)), eastl::move(Lease));
    }

    template <typename Functor>
    bool SubmitLambda(Functor&& InFunctor)
    {
        FAsyncTaskDelegate Del;
        Del.BindLambda(eastl::forward<Functor>(InFunctor));
        return Submit(eastl::move(Del));
    }

    // Prohibited from pool worker threads to prevent self-deadlock
    void WaitForAll();
    uint32_t GetThreadCount() const;

    private:
    FThreadPool() = default;
    ~FThreadPool();

    struct FImpl;
    bool SubmitLeased(FAsyncTaskDelegate Task, FModuleLease Lease);
    mutable FMutex PoolMutex;
    TSharedPtr<FImpl> Impl;
    EPoolState State = EPoolState::Stopped;
    std::thread::id OwningThreadID;
};
