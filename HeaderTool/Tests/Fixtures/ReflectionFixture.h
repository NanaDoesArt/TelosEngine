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
        GENERATED()
        virtual float Read() const = 0;
    };

    namespace Data
    {
        RINTERFACE() class IInventory
        {
            GENERATED()
            virtual int Count() const = 0;
        };
    }

    RCLASS() class FRoot
    {
        GENERATED()
    };

    namespace Nested
    {
        RCLASS() class FChild : public FRoot
        {
            GENERATED()
        };
    }

    class FContainer
    {
    public:
        RCLASS() class FNested
        {
            GENERATED()
        };
    };
}
