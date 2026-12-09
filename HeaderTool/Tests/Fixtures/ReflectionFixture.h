#pragma once

#include "ReflectionAnnotations.h"

// RCLASS(FakeComment) must not be discovered.
namespace Fixture
{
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
