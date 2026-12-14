#pragma once

#include "Object/Object.h"
#include "Object/ObjectRegistry.h"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include <utility>

// An intrusive lifetime pin for an RObject. The handle is not an Outer and does not
// participate in the ownership tree: it only keeps the target alive. Destroy(target)
// becomes a deferred-destruction request while any shared handles remain. The final
// handle release completes destruction.
//
// Shared-reference cycles are not collected. Use TWeakObjectPtr for back-edges and
// observer relationships; use TSharedObjectPtr for edges that genuinely own lifetime.
// Handle resolution, copying, assignment and destruction follow the object registry's
// game-thread contract.
template <typename T>
class TSharedObjectPtr
{
    static_assert(std::is_base_of_v<RObject, T>,
        "TSharedObjectPtr<T> requires T to inherit from RObject.");

public:
    TSharedObjectPtr() = default;
    TSharedObjectPtr(std::nullptr_t) {}

    TSharedObjectPtr(T* Object)
    {
        Acquire(Object);
    }

    TSharedObjectPtr(const TSharedObjectPtr& Other)
    {
        AcquireID(Other.ObjectUniqueID, true);
    }

    TSharedObjectPtr(TSharedObjectPtr&& Other) noexcept
        : ObjectUniqueID(std::exchange(Other.ObjectUniqueID, 0))
    {
    }

    ~TSharedObjectPtr()
    {
        Reset();
    }

    TSharedObjectPtr& operator=(const TSharedObjectPtr& Other)
    {
        if (this != &Other)
            AssignID(Other.ObjectUniqueID, true);
        return *this;
    }

    TSharedObjectPtr& operator=(TSharedObjectPtr&& Other) noexcept
    {
        if (this != &Other)
        {
            Reset();
            ObjectUniqueID = std::exchange(Other.ObjectUniqueID, 0);
        }
        return *this;
    }

    TSharedObjectPtr& operator=(T* Object)
    {
        Assign(Object);
        return *this;
    }

    TSharedObjectPtr& operator=(std::nullptr_t)
    {
        Reset();
        return *this;
    }

    T* Get() const
    {
        if (!ObjectUniqueID)
            return nullptr;
        return Cast<T>(FObjectRegistry::Get().FindSharedInstance(ObjectUniqueID));
    }

    bool IsValid() const { return Get() != nullptr; }
    bool IsNull() const { return ObjectUniqueID == 0; }
    uint64_t GetUniqueID() const { return ObjectUniqueID; }
    explicit operator bool() const { return IsValid(); }

    T* operator->() const
    {
        T* Object = Get();
        if (!Object)
        {
            TELOS_LOG(LogCore, Fatal,
                "[TSharedObjectPtr] Attempted to dereference an invalid object handle (ID {}).",
                ObjectUniqueID);
            std::abort();
        }
        return Object;
    }

    T& operator*() const { return *operator->(); }

    void Reset()
    {
        const uint64_t PreviousID = std::exchange(ObjectUniqueID, 0);
        if (PreviousID)
            FObjectRegistry::Get().ReleaseSharedReference(PreviousID);
    }

    bool operator==(const TSharedObjectPtr& Other) const
    {
        return ObjectUniqueID == Other.ObjectUniqueID;
    }
    bool operator!=(const TSharedObjectPtr& Other) const
    {
        return !(*this == Other);
    }
    bool operator==(std::nullptr_t) const { return !IsValid(); }
    bool operator!=(std::nullptr_t) const { return IsValid(); }

private:
    void Acquire(T* Object)
    {
        AcquireID(FObjectRegistry::Get().FindUniqueID(Object));
    }

    void AcquireID(uint64_t ID, bool bAllowPendingDestroy = false)
    {
        if (ID && FObjectRegistry::Get().AddSharedReference(ID, bAllowPendingDestroy))
            ObjectUniqueID = ID;
    }

    void Assign(T* Object)
    {
        AssignID(FObjectRegistry::Get().FindUniqueID(Object));
    }

    void AssignID(uint64_t ID, bool bAllowPendingDestroy = false)
    {
        if (ID == ObjectUniqueID)
            return;

        // Acquire first, so assigning another handle to the same target never creates
        // a moment in which the last pin disappears and destroys the object.
        if (ID && !FObjectRegistry::Get().AddSharedReference(ID, bAllowPendingDestroy))
            return;

        const uint64_t PreviousID = std::exchange(ObjectUniqueID, ID);
        if (PreviousID)
            FObjectRegistry::Get().ReleaseSharedReference(PreviousID);
    }

    uint64_t ObjectUniqueID = 0;
};

namespace eastl
{
    template <typename T>
    struct hash<TSharedObjectPtr<T>>
    {
        std::size_t operator()(const TSharedObjectPtr<T>& Pointer) const
        {
            return static_cast<std::size_t>(Pointer.GetUniqueID());
        }
    };
}

namespace PropertyAccessorDetail
{
    template <typename T>
    struct TIsEngineObjectReference<TSharedObjectPtr<T>, void> : std::true_type {};

    template <typename T>
    struct TEngineReferencePointer<TSharedObjectPtr<T>, void>
    {
        static void* ToObject(const TSharedObjectPtr<T>& Pointer)
        {
            T* Object = Pointer.Get();
            return Object ? static_cast<void*>(static_cast<RObject*>(Object)) : nullptr;
        }
        static void FromObject(TSharedObjectPtr<T>& Destination, void* Object)
        {
            Destination = Object ? static_cast<T*>(static_cast<RObject*>(Object)) : nullptr;
        }
        static FString GetPersistentID(const TSharedObjectPtr<T>& Pointer)
        {
            T* Object = Pointer.Get();
            return Object ? static_cast<RObject*>(Object)->GetPersistentID() : FString();
        }
    };
}
