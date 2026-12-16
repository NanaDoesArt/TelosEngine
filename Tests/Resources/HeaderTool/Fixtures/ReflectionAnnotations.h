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

// The fixture mirrors the production prefix markers: HeaderTool reads metadata
// from macro arguments, and the compiler sees no declaration attribute.
#define RCLASS(...)
#define RSTRUCT(...)
#define RINTERFACE()
