#pragma once

template <typename TReflectedType>
struct TGeneratedReflectionAccess;

#if defined(__clang__)
    #define RPROPERTY(...) __attribute__((annotate("Telos.Reflection.Property")))
    #define RFUNCTION(...) __attribute__((annotate("Telos.Reflection.Function")))
#else
    #define RPROPERTY(...)
    #define RFUNCTION(...)
#endif

#define RCLASS()
#define RSTRUCT()
#define RINTERFACE()
