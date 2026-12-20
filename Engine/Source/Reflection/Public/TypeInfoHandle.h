#pragma once

#include "Modules/ModuleManager.h"
#include <cstdlib>
#include <utility>

struct FTypeInfo;

// Pins the module that owns reflected metadata and all callbacks reachable from it.
class FTypeInfoHandle
{
public:
    FTypeInfoHandle() = default;
    FTypeInfoHandle(const FTypeInfoHandle&) = default;
    FTypeInfoHandle& operator=(const FTypeInfoHandle&) = default;
    FTypeInfoHandle(FTypeInfoHandle&&) noexcept = default;
    FTypeInfoHandle& operator=(FTypeInfoHandle&&) noexcept = default;

    const FTypeInfo* Get() const { return IsValid() ? Type : nullptr; }
    const FTypeInfo* operator->() const { if (!IsValid()) std::abort(); return Type; }
    const FTypeInfo& operator*() const { if (!IsValid()) std::abort(); return *Type; }
    bool IsValid() const { return Type != nullptr && Lease.IsValid(); }
    explicit operator bool() const { return IsValid(); }
    void Reset() { Type = nullptr; Lease.Reset(); }

private:
    friend class FReflectionRegistry;
    FTypeInfoHandle(const FTypeInfo* InType, FModuleLease&& InLease)
        : Type(InType), Lease(std::move(InLease)) {}

    const FTypeInfo* Type = nullptr;
    FModuleLease Lease;
};
