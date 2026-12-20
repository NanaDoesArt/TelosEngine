#pragma once

#include "HAL/Memory.h"
#include <EASTL/unordered_set.h>
#include <cstdint>

// Engine-facing hash set backed by EASTL. Use TSet for persistent engine state;
// use STL containers only for implementation-local interop or third-party APIs.
template <typename ElementType>
class TSet
{
public:
    bool Add(const ElementType& Element) { return Data.insert(Element).second; }
    bool Add(ElementType&& Element) { return Data.insert(eastl::move(Element)).second; }
    bool Contains(const ElementType& Element) const { return Data.find(Element) != Data.end(); }
    bool Remove(const ElementType& Element) { return Data.erase(Element) != 0; }
    void Empty() { Data.clear(); }
    int32_t Num() const { return static_cast<int32_t>(Data.size()); }
    bool IsEmpty() const { return Data.empty(); }
    void Reserve(int32_t Capacity)
    {
        if (Capacity > 0)
            Data.reserve(static_cast<size_t>(Capacity));
    }

    auto begin() { return Data.begin(); }
    auto end() { return Data.end(); }
    auto begin() const { return Data.begin(); }
    auto end() const { return Data.end(); }

private:
    eastl::unordered_set<ElementType> Data;
};
