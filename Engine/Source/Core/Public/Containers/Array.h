#pragma once
#include "HAL/Memory.h"
#include <EASTL/vector.h>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <limits>

template <typename T>
class TArray
{
public:
    // Num() is int32_t, so this is the largest representable element count. Growing past it
    // would silently wrap the advertised size.
    static constexpr int32_t MaxSize = std::numeric_limits<int32_t>::max();

    TArray() = default;
    TArray(std::initializer_list<T> InitList) : Data(InitList) {}

    void Add(const T& Item)
    {
        CheckCanGrow();
        Data.push_back(Item);
    }
    void Add(T&& Item)
    {
        CheckCanGrow();
        Data.push_back(eastl::move(Item));
    }

    template <typename... Args>
    T& Emplace(Args&&... args)
    {
        CheckCanGrow();
        return Data.emplace_back(eastl::forward<Args>(args)...);
    }

    void RemoveAt(int32_t Index)
    {
        if (IsValidIndex(Index))
        {
            Data.erase(Data.begin() + Index);
        }
    }

    void RemoveAtSwap(int32_t Index)
    {
        if (IsValidIndex(Index))
        {
            Data[Index] = eastl::move(Data.back());
            Data.pop_back();
        }
    }

    bool Remove(const T& Item)
    {
        auto It = eastl::find(Data.begin(), Data.end(), Item);
        if (It != Data.end())
        {
            Data.erase(It);
            return true;
        }
        return false;
    }

    bool Contains(const T& Item) const
    {
        return eastl::find(Data.begin(), Data.end(), Item) != Data.end();
    }

    void Reserve(int32_t Capacity)
    {
        if (Capacity <= 0)
        {
            return;
        }
        Data.reserve(static_cast<size_t>(Capacity));
    }

    // Sets the number of live elements. Newly-created elements are value-initialized.
    // The public count remains int32_t even though EASTL's vector uses size_t.
    void SetNum(int32_t NewNum)
    {
        if (NewNum < 0)
        {
            assert(false && "TArray SetNum requires a non-negative size.");
            std::abort();
        }

        // NewNum is int32_t, so it cannot exceed the public MaxSize limit.
        Data.resize(static_cast<size_t>(NewNum));
    }

    // Appends a raw range of elements, copy-constructing them directly into the
    // destination. Unlike SetNum followed by memcpy, this does not value-initialize
    // the appended storage first.
    void Append(const T* Items, int32_t Count)
    {
        if (Count <= 0)
        {
            return;
        }
        if (!Items || Count > MaxSize - Num())
        {
            assert(false && "TArray Append received an invalid range.");
            std::abort();
        }
        Data.insert(Data.end(), Items, Items + Count);
    }

    void Empty(int32_t Slack = 0)
    {
        Data.clear();
        if (Slack > 0)
        {
            Data.reserve(static_cast<size_t>(Slack));
        }
    }

    // Exchanges storage with another array without copying elements.
    void Swap(TArray& Other)
    {
        Data.swap(Other.Data);
    }

    int32_t Num() const { return static_cast<int32_t>(Data.size()); }
    bool IsEmpty() const { return Data.empty(); }
    bool IsFull() const { return Data.size() >= static_cast<size_t>(MaxSize); }
    bool IsValidIndex(int32_t Index) const { return Index >= 0 && Index < Num(); }

    T* GetData() { return Data.data(); }
    const T* GetData() const { return Data.data(); }

    T& operator[](int32_t Index) { return Data[static_cast<size_t>(Index)]; }
    const T& operator[](int32_t Index) const { return Data[static_cast<size_t>(Index)]; }

    // Range-based for loop support
    auto begin() { return Data.begin(); }
    auto end() { return Data.end(); }
    auto begin() const { return Data.begin(); }
    auto end() const { return Data.end(); }

private:
    void CheckCanGrow() const
    {
        if (!IsFull())
        {
            return;
        }

        // Exceeding the advertised int32_t limit is not recoverable: Num() could no longer
        // describe the container. Fail loudly in every configuration rather than wrapping.
        assert(false && "TArray exceeded its int32_t element limit.");
        std::abort();
    }

    eastl::vector<T> Data;
};