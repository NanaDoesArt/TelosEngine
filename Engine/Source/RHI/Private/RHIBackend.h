#pragma once

#include "Modules/ModularFeature.h"
#include "RHI/RHIDevice.h"

// Internal provider interface for RHI implementations compiled into Engine::RHI.
// Providers publish through the module feature registry but never expose LLGL,
// NRI, or other native API types through the public RHI contract.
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
