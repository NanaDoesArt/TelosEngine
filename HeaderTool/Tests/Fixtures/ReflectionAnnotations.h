#pragma once

#if defined(__clang__)
    #define RCLASS() __attribute__((annotate("Telos.Reflection.Class")))
    #define RSTRUCT()
#else
    #define RCLASS()
    #define RSTRUCT()
#endif
