#pragma once
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"
#include <EASTL/functional.h>
#include <cassert>
#include <cstdint>
#include <type_traits>

struct FDelegateHandle
{
    uint64_t ID = 0;

    bool IsValid() const { return ID != 0; }
    void Reset() { ID = 0; }

    bool operator==(const FDelegateHandle& Other) const { return ID == Other.ID; }
    bool operator!=(const FDelegateHandle& Other) const { return ID != Other.ID; }

    static Core_API FDelegateHandle Generate();
};

// ==============================================================================
// Single-Cast Delegate: TDelegate<Ret(Args...)>
// ==============================================================================
template <typename Signature>
class TDelegate;

template <typename RetType, typename... ParamTypes>
class TDelegate<RetType(ParamTypes...)>
{
public:
    TDelegate() = default;
    TDelegate(const TDelegate&) = default;
    TDelegate(TDelegate&&) noexcept = default;
    TDelegate& operator=(const TDelegate& Other)
    {
        if (this != &Other)
        {
            Callback = nullptr;
            Lease.Reset();
            Lease = Other.Lease;
            Callback = Other.Callback;
        }
        return *this;
    }
    TDelegate& operator=(TDelegate&& Other) noexcept
    {
        if (this != &Other)
        {
            Callback = nullptr;
            Lease.Reset();
            Lease = eastl::move(Other.Lease);
            Callback = eastl::move(Other.Callback);
        }
        return *this;
    }

    template <typename Functor>
    void BindLambda(Functor&& InFunctor)
    {
        FModuleLease NewLease;
        if (!AcquireOwningModuleLease<TELOS_CURRENT_MODULE_ID>(NewLease))
        {
            Unbind();
            return;
        }
        Callback = eastl::forward<Functor>(InFunctor);
        Lease = eastl::move(NewLease);
    }

    void BindStatic(RetType (*InFunc)(ParamTypes...))
    {
        FModuleLease NewLease;
        if (!AcquireOwningModuleLease<TELOS_CURRENT_MODULE_ID>(NewLease))
        {
            Unbind();
            return;
        }
        Callback = InFunc;
        Lease = eastl::move(NewLease);
    }

    void BindStatic(RetType (*InFunc)(ParamTypes...), const FString& CallbackModule)
    {
        FModuleLease NewLease;
        if (!AcquireModuleLease(CallbackModule, NewLease)) { Unbind(); return; }
        Callback = InFunc;
        Lease = eastl::move(NewLease);
    }

    template <typename UserClass>
    void BindRaw(UserClass* InObject, RetType (UserClass::*InMethod)(ParamTypes...))
    {
        FModuleLease NewLease;
        if (!AcquireOwningModuleLease<TELOS_CURRENT_MODULE_ID>(NewLease))
        {
            Unbind();
            return;
        }
        Callback = [InObject, InMethod](ParamTypes... Args) -> RetType
        {
            return (InObject->*InMethod)(eastl::forward<ParamTypes>(Args)...);
        };
        Lease = eastl::move(NewLease);
    }

    template <typename UserClass>
    void BindRaw(UserClass* InObject, RetType (UserClass::*InMethod)(ParamTypes...), const FString& CallbackModule)
    {
        FModuleLease NewLease;
        if (!AcquireModuleLease(CallbackModule, NewLease)) { Unbind(); return; }
        Callback = [InObject, InMethod](ParamTypes... Args) -> RetType
        { return (InObject->*InMethod)(eastl::forward<ParamTypes>(Args)...); };
        Lease = eastl::move(NewLease);
    }

    template <typename UserClass>
    void BindSP(const TSharedPtr<UserClass>& InObject, RetType (UserClass::*InMethod)(ParamTypes...))
    {
        static_assert(std::is_void_v<RetType>, "BindSP currently supports void-returning delegates only.");
        FModuleLease NewLease;
        if (!AcquireOwningModuleLease<TELOS_CURRENT_MODULE_ID>(NewLease))
        {
            Unbind();
            return;
        }
        TWeakPtr<UserClass> WeakObj = InObject;
        Callback = [WeakObj, InMethod](ParamTypes... Args)
        {
            if (TSharedPtr<UserClass> Pinned = WeakObj.Pin())
            {
                (Pinned.Get()->*InMethod)(eastl::forward<ParamTypes>(Args)...);
            }
        };
        Lease = eastl::move(NewLease);
    }

    bool IsBound() const { return static_cast<bool>(Callback); }
    void Unbind()
    {
        Callback = nullptr;
        Lease.Reset();
    }

    RetType Execute(ParamTypes... Args) const
    {
        assert(IsBound() && "Attempted to execute an unbound delegate.");
        return Callback(eastl::forward<ParamTypes>(Args)...);
    }

    RetType ExecuteIfBound(ParamTypes... Args) const
    {
        if (IsBound())
        {
            return Callback(eastl::forward<ParamTypes>(Args)...);
        }
        if constexpr (!std::is_void_v<RetType>)
        {
            return RetType{};
        }
    }

private:
    static bool AcquireModuleLease(const FString& OwnerModule, FModuleLease& OutLease)
    {
        if (OwnerModule.IsEmpty() || OwnerModule == FString("UnknownModule")) return true;
        OutLease = FModuleLease(OwnerModule);
        return OutLease.IsValid();
    }

    template <uint64_t ModuleId>
    static bool AcquireOwningModuleLease(FModuleLease& OutLease)
    {
        (void)ModuleId;
        const FString OwnerModule(TELOS_CURRENT_MODULE_NAME);
        if (OwnerModule.IsEmpty() || OwnerModule == FString("UnknownModule"))
            return true;
#if defined(TELOS_MODULE_LIFETIME_POLICY_VALUE) && TELOS_MODULE_LIFETIME_POLICY_VALUE == 1
        return true;
#else
        OutLease = FModuleLease(OwnerModule);
        return OutLease.IsValid();
#endif
    }

    // Callback is destroyed before Lease, so callable manager/destructor code stays mapped.
    FModuleLease Lease;
    eastl::function<RetType(ParamTypes...)> Callback;
};

// ==============================================================================
// Multi-Cast Delegate: TMulticastDelegate<Args...>
// ==============================================================================
template <typename... ParamTypes>
class TMulticastDelegate
{
public:
    using FDelegate = TDelegate<void(ParamTypes...)>;

    FDelegateHandle Add(FDelegate&& InDelegate)
    {
        FDelegateHandle Handle = FDelegateHandle::Generate();
        Bindings.Add({ Handle, eastl::move(InDelegate) });
        return Handle;
    }

    template <typename Functor>
    FDelegateHandle AddLambda(Functor&& InFunctor)
    {
        FDelegate Del;
        Del.BindLambda(eastl::forward<Functor>(InFunctor));
        return Add(eastl::move(Del));
    }

    template <typename UserClass>
    FDelegateHandle AddRaw(UserClass* InObject, void (UserClass::*InMethod)(ParamTypes...))
    {
        FDelegate Del;
        Del.BindRaw(InObject, InMethod);
        return Add(eastl::move(Del));
    }

    template <typename UserClass>
    FDelegateHandle AddSP(const TSharedPtr<UserClass>& InObject, void (UserClass::*InMethod)(ParamTypes...))
    {
        FDelegate Del;
        Del.BindSP(InObject, InMethod);
        return Add(eastl::move(Del));
    }

    bool Remove(FDelegateHandle& Handle)
    {
        if (!Handle.IsValid())
        {
            return false;
        }

        for (int32_t i = 0; i < Bindings.Num(); ++i)
        {
            if (Bindings[i].Handle == Handle)
            {
                Bindings.RemoveAtSwap(i);
                Handle.Reset();
                return true;
            }
        }
        return false;
    }

    void Clear() { Bindings.Empty(); }
    bool IsBound() const { return !Bindings.IsEmpty(); }

    void Broadcast(ParamTypes... Args) const
    {
        // Snapshot semantics: mutations during broadcast affect the next broadcast, not this one.
        TArray<FBindingEntry> Snapshot = Bindings;
        for (const FBindingEntry& Entry : Snapshot)
        {
            Entry.Delegate.ExecuteIfBound(Args...);
        }
    }

private:
    struct FBindingEntry
    {
        FDelegateHandle Handle;
        FDelegate Delegate;
    };

    TArray<FBindingEntry> Bindings;
};

template <typename OwningType, typename... ParamTypes>
class TEvent
{
    friend OwningType;

public:
    using FDelegate = TDelegate<void(ParamTypes...)>;
    FDelegateHandle Add(FDelegate&& InDelegate) { return Delegate.Add(eastl::move(InDelegate)); }

    template <typename Functor>
    FDelegateHandle AddLambda(Functor&& InFunctor) { return Delegate.AddLambda(eastl::forward<Functor>(InFunctor)); }

    template <typename UserClass>
    FDelegateHandle AddRaw(UserClass* InObject, void (UserClass::*InMethod)(ParamTypes...))
    { return Delegate.AddRaw(InObject, InMethod); }

    template <typename UserClass>
    FDelegateHandle AddSP(const TSharedPtr<UserClass>& InObject, void (UserClass::*InMethod)(ParamTypes...))
    { return Delegate.AddSP(InObject, InMethod); }

    bool Remove(FDelegateHandle& Handle) { return Delegate.Remove(Handle); }
    void Clear() { Delegate.Clear(); }
    bool IsBound() const { return Delegate.IsBound(); }

private:
    void Broadcast(ParamTypes... Args) const { Delegate.Broadcast(Args...); }
    TMulticastDelegate<ParamTypes...> Delegate;
};

#define DECLARE_DELEGATE(DelegateName) using DelegateName = TDelegate<void()>;
#define DECLARE_DELEGATE_OneParam(DelegateName, Param1) using DelegateName = TDelegate<void(Param1)>;
#define DECLARE_DELEGATE_TwoParams(DelegateName, Param1, Param2) using DelegateName = TDelegate<void(Param1, Param2)>;

#define DECLARE_MULTICAST_DELEGATE(DelegateName) using DelegateName = TMulticastDelegate<>;
#define DECLARE_MULTICAST_DELEGATE_OneParam(DelegateName, Param1) using DelegateName = TMulticastDelegate<Param1>;
#define DECLARE_MULTICAST_DELEGATE_TwoParams(DelegateName, Param1, Param2) using DelegateName = TMulticastDelegate<Param1, Param2>;

#define DECLARE_EVENT(OwningType, EventName) using EventName = TEvent<OwningType>;
#define DECLARE_EVENT_OneParam(OwningType, EventName, Param1) using EventName = TEvent<OwningType, Param1>;
#define DECLARE_EVENT_TwoParams(OwningType, EventName, Param1, Param2) using EventName = TEvent<OwningType, Param1, Param2>;

