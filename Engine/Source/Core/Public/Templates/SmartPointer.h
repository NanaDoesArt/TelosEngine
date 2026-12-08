#pragma once
#include <EASTL/shared_ptr.h>
#include <EASTL/weak_ptr.h>
#include <EASTL/unique_ptr.h>
#include "Modules/ModuleManager.h"
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <type_traits>
#include <utility>

// Specialized by the object module for engine-managed object hierarchies. The trait is
// consulted only at ownership-creation entry points after T is complete; destructors
// must not inspect it because a forward-declared T may be destroyed in another translation unit.
template <typename T, typename = void>
struct TIsRObjectType : std::false_type {};


template <typename T>
class TWeakPtr;

template <typename T>
class TSharedRef;

template <typename T>
class TSharedPtr
{
public:
    TSharedPtr() = default;
    TSharedPtr(std::nullptr_t) : Ptr(nullptr) {}
    // Do not put the RObject trait assertion here: a handle to a forward-declared
    // type may be destroyed in a translation unit that has not included Object.h.
    // Ownership entry points enforce the rule once T is complete.
    ~TSharedPtr() = default;

    TSharedPtr(const TSharedPtr&) = default;
    TSharedPtr& operator=(const TSharedPtr& Other)
    {
        if (this != &Other)
        {
            Ptr.reset();
            Lease.Reset();
            Lease = Other.Lease;
            Ptr = Other.Ptr;
        }
        return *this;
    }
    TSharedPtr(TSharedPtr&&) noexcept = default;
    TSharedPtr& operator=(TSharedPtr&& Other)
    {
        if (this != &Other)
        {
            Ptr.reset();
            Lease.Reset();
            Lease = std::move(Other.Lease);
            Ptr = eastl::move(Other.Ptr);
        }
        return *this;
    }

    template <typename Derived, typename = std::enable_if_t<std::is_convertible_v<Derived*, T*>>>
    TSharedPtr(const TSharedPtr<Derived>& Other) : Lease(Other.Lease), Ptr(Other.Ptr) {}

    bool IsValid() const { return Ptr != nullptr; }
    explicit operator bool() const { return IsValid(); }

    T* Get() const { return Ptr.get(); }
    T* operator->() const { return Ptr.get(); }
    T& operator*() const { return *Ptr; }

    void Reset() { Ptr.reset(); Lease.Reset(); }
    int32_t GetSharedReferenceCount() const { return static_cast<int32_t>(Ptr.use_count()); }
    TSharedRef<T> ToSharedRef() const;

private:
    explicit TSharedPtr(const eastl::shared_ptr<T>& InPtr, const FModuleLease& InLease) : Lease(InLease), Ptr(InPtr) {}

    template <typename U>
    friend class TSharedPtr;

    template <typename U>
    friend class TWeakPtr;

    template <typename U, uint64_t ModuleId, typename... Args>
    friend TSharedPtr<U> MakeShared(Args&&... args);

    // Member order is intentional: Ptr is destroyed before Lease, so EASTL's
    // virtual control-block callbacks finish while the originating module is pinned.
    FModuleLease Lease;
    eastl::shared_ptr<T> Ptr;
};

// A non-null shared handle. It deliberately wraps TSharedPtr rather than
// duplicating EASTL ownership and module-lease bookkeeping.
template <typename T>
class TSharedRef
{
public:
    TSharedRef(const TSharedRef&) = default;
    TSharedRef& operator=(const TSharedRef&) = default;

    // A moved-from shared reference must remain non-null. Copying the small
    // wrapper here preserves that invariant while retaining normal ownership.
    TSharedRef(TSharedRef&& Other) : Ptr(Other.Ptr) {}
    TSharedRef& operator=(TSharedRef&& Other)
    {
        Ptr = Other.Ptr;
        return *this;
    }

    T* Get() const { return Ptr.Get(); }
    T* operator->() const { return Ptr.Get(); }
    T& operator*() const { return *Ptr; }
    int32_t GetSharedReferenceCount() const { return Ptr.GetSharedReferenceCount(); }

    operator TSharedPtr<T>() const { return Ptr; }

private:
    explicit TSharedRef(const TSharedPtr<T>& InPtr) : Ptr(InPtr)
    {
        // ToSharedRef() is a checked conversion, not a nullable construction path.
        if (!Ptr.IsValid())
        {
            assert(false && "Cannot create TSharedRef from an invalid TSharedPtr.");
            std::abort();
        }
    }

    TSharedPtr<T> Ptr;

    friend class TSharedPtr<T>;
};

template <typename T>
TSharedRef<T> TSharedPtr<T>::ToSharedRef() const
{
    return TSharedRef<T>(*this);
}

template <typename T>
class TWeakPtr
{
public:
    TWeakPtr() = default;
    TWeakPtr(const TSharedPtr<T>& Shared) : Lease(Shared.Lease), Ptr(Shared.Ptr)
    {
        static_assert(sizeof(T) > 0, "Creating a weak shared pointer requires a complete type.");
        static_assert(!TIsRObjectType<T>::value, "TWeakPtr cannot reference RObject subclasses! Use TWeakObjectPtr<T> instead.");
    }

    ~TWeakPtr() = default;

    TWeakPtr(const TWeakPtr&) = default;
    TWeakPtr& operator=(const TWeakPtr& Other)
    {
        if (this != &Other)
        {
            Ptr.reset();
            Lease.Reset();
            Lease = Other.Lease;
            Ptr = Other.Ptr;
        }
        return *this;
    }
    TWeakPtr(TWeakPtr&&) noexcept = default;
    TWeakPtr& operator=(TWeakPtr&& Other)
    {
        if (this != &Other)
        {
            Ptr.reset();
            Lease.Reset();
            Lease = eastl::move(Other.Lease);
            Ptr = eastl::move(Other.Ptr);
        }
        return *this;
    }

    TSharedPtr<T> Lock() const
    {
        eastl::shared_ptr<T> Locked = Ptr.lock();
        return Locked ? TSharedPtr<T>(Locked, Lease) : TSharedPtr<T>();
    }
    bool IsValid() const { return !Ptr.expired(); }
    void Reset() { Ptr.reset(); Lease.Reset(); }

private:
    // The weak control block is released before the lease that protects its finalizer.
    FModuleLease Lease;
    eastl::weak_ptr<T> Ptr;
};

template <typename T>
class TUniquePtr
{
public:
    TUniquePtr() = default;
    TUniquePtr(std::nullptr_t) : Ptr(nullptr) {}
    explicit TUniquePtr(T* RawPtr) : Ptr(RawPtr)
    {
        static_assert(sizeof(T) > 0, "Raw-pointer ownership requires a complete type.");
        static_assert(!TIsRObjectType<T>::value, "TUniquePtr cannot manage RObject subclasses! Use NewObject<T>(Outer) instead.");
    }

    ~TUniquePtr() = default;

    TUniquePtr(const TUniquePtr&) = delete;
    TUniquePtr& operator=(const TUniquePtr&) = delete;

    TUniquePtr(TUniquePtr&&) noexcept = default;
    TUniquePtr& operator=(TUniquePtr&&) noexcept = default;

    bool IsValid() const { return Ptr != nullptr; }
    explicit operator bool() const { return IsValid(); }

    T* Get() const { return Ptr.get(); }
    T* operator->() const { return Ptr.get(); }
    T& operator*() const { return *Ptr; }

    T* Release() { return Ptr.release(); }
    void Reset(T* NewPtr = nullptr)
    {
        static_assert(sizeof(T) > 0, "Raw-pointer ownership requires a complete type.");
        static_assert(!TIsRObjectType<T>::value, "TUniquePtr cannot manage RObject subclasses! Use NewObject<T>(Outer) instead.");
        Ptr.reset(NewPtr);
    }

private:
    eastl::unique_ptr<T> Ptr;
};

// ModuleId is part of the specialization identity. The owner name and effective
// lifetime policy below are module-specific, so baked modules must not share this instantiation.
template <typename T, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID, typename... Args>
TSharedPtr<T> MakeShared(Args&&... args)
{
    static_assert(sizeof(T) > 0, "MakeShared requires a complete type.");
    static_assert(!TIsRObjectType<T>::value, "RObject subclasses cannot use MakeShared! Use NewObject<T>(Outer) instead.");
    const FString OwnerModule(TELOS_CURRENT_MODULE_NAME);
    FModuleLease Lease;
    const bool bHostOwned = OwnerModule == FString("UnknownModule");

    // Resident modules are guaranteed to remain mapped until process termination,
    // so their shared allocations do not need to acquire runtime unload-protection
    // leases. The effective policy is resolved by CMake across the dependency graph
    // and emitted as this module's compile definition.
#if !defined(TELOS_MODULE_LIFETIME_POLICY_VALUE) || TELOS_MODULE_LIFETIME_POLICY_VALUE != 1
    if (!bHostOwned)
    {
        Lease = FModuleLease(OwnerModule);
        if (!Lease.IsValid())
        {
            assert(false && "MakeShared was called outside the owning module's leaseable lifetime.");
            return TSharedPtr<T>();
        }
    }
#endif

    eastl::shared_ptr<T> Shared =
        eastl::make_shared<T>(eastl::forward<Args>(args)...);
    return TSharedPtr<T>(Shared, Lease);
}

template <typename T, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID, typename... Args>
TSharedRef<T> MakeSharedRef(Args&&... args)
{
    return MakeShared<T, ModuleId>(eastl::forward<Args>(args)...).ToSharedRef();
}

template <typename T, typename... Args>
TSharedRef<T> MakeSharedRef(Args&&... args)
{
    static_assert(sizeof(T) > 0, "MakeSharedRef requires a complete type.");
    return MakeShared<T>(eastl::forward<Args>(args)...).ToSharedRef();
}

template <typename T, typename... Args>
TUniquePtr<T> MakeUnique(Args&&... args)
{
    static_assert(sizeof(T) > 0, "MakeUnique requires a complete type.");
    static_assert(!TIsRObjectType<T>::value, "RObject subclasses cannot use MakeUnique! Use NewObject<T>(Outer) instead.");
    return TUniquePtr<T>(new T(eastl::forward<Args>(args)...));
}
