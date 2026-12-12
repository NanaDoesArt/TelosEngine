#pragma once

#include "Object/Interface.h"
#include "Modules/ModularFeature.h"
#include "Templates/SmartPointer.h"
#include "InterfaceTest.generated.h"

RINTERFACE()
class IInterfaceLifetimeProbe
{
    GENERATED()

public:
    virtual ~IInterfaceLifetimeProbe() = default;
    virtual int32_t GetProbeValue() const = 0;
};

// Cross-module feature used to verify typed discovery and automatic provider cleanup.
class IInterfaceLifetimeFeature : public IModularFeature
{
public:
    static const char* GetModularFeatureName()
    {
        return "Tests.InterfaceLifetimeFeature";
    }

    virtual int32_t GetFeatureValue() const = 0;
    virtual TSharedPtr<int32_t> CreateSharedValue() const = 0;
};
