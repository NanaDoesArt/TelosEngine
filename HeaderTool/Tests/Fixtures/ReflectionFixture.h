#pragma once

#if defined(__clang__)
    #define RCLASS(Name) \
        static constexpr bool TelosReflectionClassMarker \
            __attribute__((annotate("Telos.Reflection.Class"))) = true;
#else
    #define RCLASS(Name) static constexpr bool TelosReflectionClassMarker = true;
#endif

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
