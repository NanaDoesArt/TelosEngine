#pragma once

#include "ReflectionAnnotations.h"
#include "ReflectionFixture.generated.h"

// RCLASS(FakeComment) must not be discovered.
namespace Fixture
{
    RSTRUCT() struct FVector
    {
        float X = 0.0f;
        float Y = 0.0f;
    };

    namespace Data
    {
        RSTRUCT() struct FPlayerData
        {
            int Health = 100;
        };
    }

    RINTERFACE() class ISensor
    {
        virtual float Read() const = 0;
    };

    namespace Data
    {
        RINTERFACE() class IInventory
        {
            virtual int Count() const = 0;
        };
    }

    RCLASS() class FRoot
    {
    };

    namespace Nested
    {
        RCLASS() class FChild : public FRoot
        {
        };
    }

    class FContainer
    {
    public:
        RCLASS() class FNested
        {
        };
    };
}
