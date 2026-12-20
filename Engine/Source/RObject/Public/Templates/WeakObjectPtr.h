#pragma once
#include "Object/Object.h"
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include "Object/ObjectRegistry.h"

template <typename T>
class TWeakObjectPtr
{
    static_assert(std::is_base_of_v<RObject, T>, "TWeakObjectPtr<T> requires T to inherit from RObject!");

public:
    // Weak handles do not pin objects, but their registry resolution and assignment are
    // still game-thread operations. Worker threads must not resolve or mutate them.
    TWeakObjectPtr() = default;
    TWeakObjectPtr(std::nullptr_t) : ObjectUniqueID(0) {}
    TWeakObjectPtr(const T* InObject)
    {
        ObjectUniqueID = FObjectRegistry::Get().FindUniqueID(InObject);
    }

    TWeakObjectPtr& operator=(const T* InObject)
    {
        ObjectUniqueID = FObjectRegistry::Get().FindUniqueID(InObject);
        return *this;
    }

    T* Get() const
    {
        if (ObjectUniqueID == 0)
        {
            return nullptr;
        }
        RObject* Found = FObjectRegistry::Get().FindInstance(ObjectUniqueID);
        return Cast<T>(Found);
    }

    bool IsValid() const { return Get() != nullptr; }
    bool IsNull() const { return ObjectUniqueID == 0; }
    bool IsStale() const { return ObjectUniqueID != 0 && !IsValid(); }
    uint64_t GetUniqueID() const { return ObjectUniqueID; }
    explicit operator bool() const { return IsValid(); }
    void Reset() { ObjectUniqueID = 0; }
    TWeakObjectPtr& operator=(std::nullptr_t) { Reset(); return *this; }

    // Dereferencing an expired weak handle is a programming error. Fail at the
    // handle boundary rather than allowing a null dereference or stale address.
    T* operator->() const
    {
        T* Object = Get();
        if (!Object)
        {
            TELOS_LOG(LogCore, Fatal, "[TWeakObjectPtr] Attempted to dereference an invalid object handle (ID {}).",
                ObjectUniqueID);
            std::abort();
        }
        return Object;
    }

    T& operator*() const { return *operator->(); }

    bool operator==(const TWeakObjectPtr& Other) const { return ObjectUniqueID == Other.ObjectUniqueID; }
    bool operator!=(const TWeakObjectPtr& Other) const { return ObjectUniqueID != Other.ObjectUniqueID; }
    bool operator==(std::nullptr_t) const { return !IsValid(); }
    bool operator!=(std::nullptr_t) const { return IsValid(); }

private:
    uint64_t ObjectUniqueID = 0;
};

namespace eastl
{
    template <typename T>
    struct hash<TWeakObjectPtr<T>>
    {
        std::size_t operator()(const TWeakObjectPtr<T>& Pointer) const
        {
            return static_cast<std::size_t>(Pointer.GetUniqueID());
        }
    };
}

namespace PropertyAccessorDetail
{
    template <typename T>
    struct TIsEngineObjectReference<TWeakObjectPtr<T>, void> : std::true_type {};

    template <typename T>
    struct TEngineReferencePointer<TWeakObjectPtr<T>, void>
    {
        static void* ToObject(const TWeakObjectPtr<T>& Pointer)
        {
            T* Object = Pointer.Get();
            return Object ? static_cast<void*>(static_cast<RObject*>(Object)) : nullptr;
        }
        static void FromObject(TWeakObjectPtr<T>& Destination, void* Object)
        {
            Destination = Object ? static_cast<T*>(static_cast<RObject*>(Object)) : nullptr;
        }
        static FString GetPersistentID(const TWeakObjectPtr<T>& Pointer)
        {
            T* Object = Pointer.Get();
            return Object ? static_cast<RObject*>(Object)->GetPersistentID() : FString();
        }
    };
}
