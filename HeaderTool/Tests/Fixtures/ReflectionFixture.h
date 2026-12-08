#pragma once

#include "ReflectionAnnotations.h"

// RCLASS(FakeComment) must not be discovered.
namespace Fixture
{
    class FRoot
    {
        RCLASS(FRoot)
    };

    namespace Nested
    {
        class FChild : public FRoot
        {
            RCLASS(FChild)
        };
    }

    class FContainer
    {
    public:
        class FNested
        {
            RCLASS(FNested)
        };
    };
}
