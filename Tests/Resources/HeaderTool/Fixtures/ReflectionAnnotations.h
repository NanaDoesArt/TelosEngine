#pragma once

template <typename TReflectedType>
struct TGeneratedReflectionAccess;

#if defined(__clang__)
    #define RPROPERTY(...) __attribute__((annotate("Telos.Reflection.Property", #__VA_ARGS__)))
    #define RFUNCTION(...) __attribute__((annotate("Telos.Reflection.Function", #__VA_ARGS__)))
#else
    #define RPROPERTY(...)
    #define RFUNCTION(...)
#endif

#if defined(__clang__)
    #define RCLASS(...) __attribute__((annotate("Telos.Reflection.Class", #__VA_ARGS__)))
    #define RSTRUCT(...) __attribute__((annotate("Telos.Reflection.Struct", #__VA_ARGS__)))
#else
    #define RCLASS(...)
    #define RSTRUCT(...)
#endif
#define RINTERFACE()
