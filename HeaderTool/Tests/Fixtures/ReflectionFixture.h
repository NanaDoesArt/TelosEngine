#pragma once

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
}
