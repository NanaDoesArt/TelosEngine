#pragma once

#include "RHIAPI.h"
#include "Modules/ModularFeature.h"
#include "RHI/RHIDevice.h"

// A backend publishes a factory through the module feature registry. The feature
// name is intentionally stable: consumers ask for "RHI", not for "BGFX".
class RHI_API IRHIBackend : public IModularFeature
{
public:
    static const char* GetModularFeatureName() { return "RHI"; }

    virtual const char* GetName() const = 0;
    virtual TUniquePtr<IRHIDevice> CreateDevice() = 0;
};
