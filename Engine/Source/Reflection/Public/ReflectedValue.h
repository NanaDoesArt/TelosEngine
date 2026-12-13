#pragma once

#include "ReflectionRegistry.h"
#include <new>
#include <utility>
#include <cstddef>
#include <exception>

// Owns one reflected value and the module lease required by its operations.
//
// The value is constructed and destroyed through the exact callbacks generated in
// its declaring module. Keeping the FTypeInfoHandle for the entire value lifetime
// prevents that module from unloading while its constructor/destructor/assignment
// callbacks or vtable may still be needed.
//
// This is intentionally a value-type facility. ETypeKind::Class instances remain
// owned by RObject/FObjectRegistry and must be created with NewObject<T>().
class Reflection_API FReflectedValue
{
public:
    FReflectedValue() = default;
    FReflectedValue(const FReflectedValue&) = delete;
    FReflectedValue& operator=(const FReflectedValue&) = delete;

    FReflectedValue(FReflectedValue&& Other) noexcept
        : TypeHandle(std::move(Other.TypeHandle))
        , Storage(std::exchange(Other.Storage, nullptr))
        , bConstructed(std::exchange(Other.bConstructed, false))
    {
    }

    FReflectedValue& operator=(FReflectedValue&& Other) noexcept
    {
        if (this != &Other)
        {
            Reset();
            TypeHandle = std::move(Other.TypeHandle);
            Storage = std::exchange(Other.Storage, nullptr);
            bConstructed = std::exchange(Other.bConstructed, false);
        }
        return *this;
    }

    ~FReflectedValue() { Reset(); }

    static FReflectedValue Create(FTypeInfoHandle Type)
    {
        FReflectedValue Result;
        if (!Type || Type->Kind == ETypeKind::Class ||
            !Type->Operations.Construct || !Type->Operations.Destruct ||
            Type->Size == 0 || Type->Alignment == 0)
        {
            return Result;
        }

        void* Memory = nullptr;
        try
        {
            Memory = ::operator new(Type->Size, std::align_val_t(Type->Alignment));
            Type->Operations.Construct(Memory);
        }
        catch (...)
        {
            if (Memory)
                ::operator delete(Memory, std::align_val_t(Type->Alignment));
            return Result;
        }

        Result.TypeHandle = std::move(Type);
        Result.Storage = Memory;
        Result.bConstructed = true;
        return Result;
    }

    void Reset() noexcept
    {
        if (Storage)
        {
            if (bConstructed && TypeHandle && TypeHandle->Operations.Destruct)
            {
                try
                {
                    TypeHandle->Operations.Destruct(Storage);
                }
                catch (...)
                {
                    // Destructors must not throw across reflected lifetime boundaries.
                    std::terminate();
                }
            }
            const std::size_t Alignment = TypeHandle ? TypeHandle->Alignment : alignof(std::max_align_t);
            ::operator delete(Storage, std::align_val_t(Alignment));
        }
        Storage = nullptr;
        bConstructed = false;
        TypeHandle.Reset();
    }

    bool IsValid() const { return Storage != nullptr && bConstructed && static_cast<bool>(TypeHandle); }
    explicit operator bool() const { return IsValid(); }

    void* GetData() { return IsValid() ? Storage : nullptr; }
    const void* GetData() const { return IsValid() ? Storage : nullptr; }
    const FTypeInfo* GetType() const { return IsValid() ? TypeHandle.Get() : nullptr; }

private:
    FTypeInfoHandle TypeHandle;
    void* Storage = nullptr;
    bool bConstructed = false;
};
