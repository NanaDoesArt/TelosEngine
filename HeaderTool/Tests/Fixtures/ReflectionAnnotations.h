#pragma once

#if defined(__clang__)
    #define RCLASS() __attribute__((annotate("Telos.Reflection.Class")))
    #define RSTRUCT() __attribute__((annotate("Telos.Reflection.Struct")))
    #define RINTERFACE() __attribute__((annotate("Telos.Reflection.Interface")))
#else
    #define RCLASS()
    #define RSTRUCT()
    #define RINTERFACE()
#endif
