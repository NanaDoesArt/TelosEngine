#pragma once

#include "AllocatorProbeAPI.h"
#include "Templates/SmartPointer.h"

struct FAllocatorProbeObject
{
    explicit FAllocatorProbeObject(int32_t* InDestroyCount)
        : DestroyCount(InDestroyCount)
    {
    }

    ~FAllocatorProbeObject()
    {
        if (DestroyCount)
        {
            ++(*DestroyCount);
        }
    }

    int32_t* DestroyCount = nullptr;
};

// The shared handle is created by the Tests module and passed by value into this
// separate DLL. Releasing it here exercises cross-module shared ownership teardown.
AllocatorProbe_API void ReleaseSharedPointerInProbeModule(
    TSharedPtr<FAllocatorProbeObject> Value);

// Explicitly pairs allocation in the Tests DLL with deletion in this DLL.
AllocatorProbe_API void DestroyRawObjectInProbeModule(FAllocatorProbeObject* Value);
