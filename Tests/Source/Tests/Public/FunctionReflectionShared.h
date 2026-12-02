#pragma once

#include "Object/Object.h"

// A reflected class declared in a header shared by more than one module.
//
// Each module that includes this header compiles its own RCLASS registrar and its own
// TClassReflection list. The first module to load owns the metadata; every later module
// registers the same class again and must produce the same function count, names,
// signatures and ordering. CrossModuleFunctionRegistration verifies that agreement.
//
// The functions use the plain in-class form, whose static variable name is the C++
// identifier. That keeps the list stable when two translation units of one module include
// this header; __COUNTER__-named overload forms are deliberately not used here.
class FSharedFunctionObject : public RObject
{
    RCLASS(FSharedFunctionObject)

public:
    FSharedFunctionObject() = default;

    int32_t Value = 0;

    int32_t Add(int32_t A, int32_t B) const { return A + B; }
    void Reset() { Value = 0; }
    void Touch() { ++Value; }
    int32_t GetValue() const { return Value; }

    // Declaration order is the expected registration order.
    RREFLECT_FUNCTION(Add);
    RREFLECT_FUNCTION(Reset);
    RREFLECT_FUNCTION(Touch);
    RREFLECT_FUNCTION(GetValue);
};
