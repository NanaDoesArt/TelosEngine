#pragma once

#include "ReflectionSupport.h"
#include "External.h"
#include "BaseInterface.generated.h"

namespace CrossModule
{
    RINTERFACE() class ISensor
    {
        GENERATED()
        virtual float Read() const = 0;
    };
}
