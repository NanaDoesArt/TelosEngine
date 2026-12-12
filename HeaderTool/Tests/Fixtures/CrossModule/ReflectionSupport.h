#pragma once

#include "ReflectionAnnotations.h"

template <typename T>
const char* QualifiedTypeName() { return ""; }

template <typename... TInterfaces>
struct TInterfaceList {};

class FObjectRegistry;

class RObject
{
public:
    virtual ~RObject() = default;
    virtual const char* GetClassName() const { return ""; }
    virtual void* GetReflectionAddress() { return this; }
};
