#pragma once

#include "Modules/ModularFeature.h"
#include "RHI/RHIDevice.h"

// Provider-facing interface for concrete RHI implementation modules.
// Implementations register during module StartupModule and are unregistered
// automatically when the owning module begins shutdown. Returned pointers are
// borrowed and must not outlive the provider module.
//
// This interface deliberately contains no native graphics API types. NRI and
// LLGL remain private implementation details of their respective modules.
class IRHIBackend : public IModularFeature
{
public:
    static const char* GetModularFeatureName() { return "RHI"; }

    virtual const char* GetName() const = 0;
    virtual bool SupportsAPI(ERHIGraphicsAPI API) const = 0;

    // Used when the request is Default or multiple providers advertise the
    // same API. Higher values are preferred.
    virtual int32_t GetPriority() const { return 0; }

    virtual TUniquePtr<IRHIDevice> CreateDevice() = 0;
};
