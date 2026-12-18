#pragma once

#include "RHIAPI.h"
#include "Modules/ModularFeature.h"
#include "RHI/RHIDevice.h"

// Backends publish their factories through the module feature registry. The
// public feature name remains independent of any graphics API or library.
class RHI_API IRHIBackend : public IModularFeature
{
public:
    static const char* GetModularFeatureName() { return "RHI"; }

    virtual const char* GetName() const = 0;
    virtual bool SupportsAPI(ERHIGraphicsAPI API) const = 0;

    // Used only when the request is Default or multiple registered backends
    // explicitly advertise the same API. Higher values are preferred.
    virtual int32_t GetPriority() const { return 0; }

    virtual TUniquePtr<IRHIDevice> CreateDevice() = 0;
};
