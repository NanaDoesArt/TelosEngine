#pragma once

#include <initializer_list>

struct FString
{
    FString(const char*) {}
};

struct FMetadataEntry
{
    FString Name;
    FString Value;
};

struct FMetadata {};
inline FMetadata MakeMetadata(std::initializer_list<FMetadataEntry>) { return {}; }

struct FPropertyInfo {};
struct FFunctionInfo {};

inline FPropertyInfo WithMetadata(FPropertyInfo Value, FMetadata) { return Value; }
inline FFunctionInfo WithMetadata(FFunctionInfo Value, FMetadata) { return Value; }

enum class ETypeKind
{
    Struct
};

template <typename TReflectedType>
struct TGeneratedReflectionAccess;

template <typename TClass>
struct TClassReflection
{
    static bool AddProperty(FPropertyInfo) { return true; }
    static bool AddFunction(FFunctionInfo) { return true; }
    static bool SetMetadata(FMetadata) { return true; }
};

template <typename TOwner, auto MemberPointer>
FPropertyInfo MakeProperty(const char*, const char*, const char*)
{
    return {};
}

template <typename TOwner, auto FunctionPointer>
FFunctionInfo MakeFunction(const char*, const char*, const char*)
{
    return {};
}

template <typename TOwner, auto FunctionPointer>
FFunctionInfo MakeOverloadFunction(const char*, const char*, const char*, const char*)
{
    return {};
}

template <typename TOwner, auto FunctionPointer>
FFunctionInfo MakeOwnedFunction(const char*, const char*, const char*)
{
    return {};
}

template <typename TOwner, auto FunctionPointer>
FFunctionInfo MakeOwnedOverloadFunction(const char*, const char*, const char*, const char*)
{
    return {};
}

template <typename TReflectedType, typename... TDescriptors>
int RegisterReflectedType(TDescriptors&&...)
{
    return 0;
}

template <typename TReflectedType, typename... TDescriptors>
int RegisterReflectedTypeWithMetadata(TDescriptors&&...)
{
    return 0;
}

#define REGISTER_OBJECT_CLASS(Type)
#define RREFLECT_TYPE(Type, Module) RegisterReflectedType<Type>()
#define RREFLECT_TYPE_WITH_MEMBERS(Type, Module, Kind, ...) \
    RegisterReflectedType<Type>(__VA_ARGS__)
