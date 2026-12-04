#pragma once

#include "Object/Interface.h"
#include "Modules/ModularFeature.h"

class IInterfaceLifetimeProbe
{
public:
    RINTERFACE(IInterfaceLifetimeProbe)

    virtual ~IInterfaceLifetimeProbe() = default;
    virtual int32_t GetProbeValue() const = 0;
};
#include "Modules/ModularFeature.h"

// Cross-module feature used to verify typed discovery and automatic provider cleanup.
class IInterfaceLifetimeFeature : public IModularFeature
{
public:
    static const char* GetModularFeatureName()
    {
        return "Tests.InterfaceLifetimeFeature";
    }

    virtual int32_t GetFeatureValue() const = 0;
};
