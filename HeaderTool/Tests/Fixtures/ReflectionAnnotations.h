#pragma once

#if defined(__clang__)
    #define RCLASS() __attribute__((annotate("Telos.Reflection.Class")))
#else
    #define RCLASS()
#endif
