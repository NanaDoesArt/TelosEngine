#pragma once

#include "ReflectionSupport.h"
#include "BaseInterface.h"
#include "DerivedDevice.generated.h"

namespace CrossModule
{
    RCLASS() class WSensor : public RObject, public ISensor
    {
        GENERATED()
    public:
        float Read() const override { return 1.0f; }
    };
}
