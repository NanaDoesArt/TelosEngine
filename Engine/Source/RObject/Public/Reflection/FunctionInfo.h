#pragma once
#include "Containers/Array.h"
#include "Containers/String.h"
#include <cstdint>
#include <initializer_list>

struct FTypeInfo;

// ==============================================================================
// Reflected function metadata
//
// A property names a value slot. A function names executable C++ code, which is a
// bigger promise: the metadata has to describe the signature before anything can
// safely call it, and the call itself has to cross a type-erased boundary.
//
// This header describes functions. It does not know how to invoke them: the
// type-erased entry point is a function pointer in FFunctionInfo, and the template
// that builds it lives in FunctionInvocation.h. Keeping the two apart lets a type
// describe a function whose signature the invoker does not support yet. That is the
// "describable first, invokable second" split: FFunctionInfo::Invoke may be null,
// and a consumer must check it before calling.
//
// Nothing here knows about RObject, Lua or script visibility. Those are consumers
// of the metadata, not part of the description.
// ==============================================================================

// One parameter of a reflected function.
//
// Type is the value type the consumer cares about, with top-level cv and the
// pointer/reference decoration removed:
//
//     void SetHealth(float Value)          -> Type float
//     void SetName(const FString& Name)    -> Type FString, bIsConst, bIsReference
//     void Apply(RObject* Target)          -> Type RObject, bIsPointer
//
// TypeName is the interned identity used to resolve Type after every module has
// registered, exactly like FPropertyInfo::TypeName. A parameter whose value type is
// void (void*, const void*) carries no TypeName: there is no registered void type.
//
// Name is the authored parameter name. C++ does not expose it through ordinary
// type information, so a registration supplies it explicitly; it is empty when the
// caller has no name (the code generator can fill it later).
struct FParameterInfo
{
    FString Name;

    // Interned identity of the value type, produced by the registration helper.
    // Null for a void pointee. Provenance and lookup key, never owned by the module.
    const char* TypeName = nullptr;

    // Resolved metadata for TypeName. Null while the value type is not registered,
    // and always null for a void pointee.
    const FTypeInfo* Type = nullptr;

    // True for 'const T', 'const T&' and 'const T*': the callee cannot modify the value
    // through this parameter.
    bool bIsConst = false;

    // True for any reference parameter. bIsRValueReference distinguishes 'T&' from 'T&&'.
    bool bIsReference = false;
    bool bIsRValueReference = false;

    // True for a pointer parameter. Type is the pointee type, not the pointer type.
    bool bIsPointer = false;
};

// How one argument's storage is represented at the type-erased call boundary.
//
// A pointer and the value it points at have the same reflected value type, so Type
// alone cannot tell the invoker what Data points at. Kind records the shape the caller
// supplied; the invoker refuses an argument whose shape does not match the parameter.
enum class EArgumentKind : uint8_t
{
    Value,      // Data points at a value of Type.
    Reference,  // Data points at an object of Type, for a T& or const T& parameter.
    Pointer     // Data points at a pointer variable whose pointee type is Type.
};

// One argument at the type-erased call boundary.
//
// Data points at caller-owned storage whose shape Kind describes. For a value parameter
// it points at the value; for a 'T&' or 'const T&' parameter it points at the referred
// object; for a pointer parameter it points at the pointer itself. The generated invoker
// knows the real parameter type and reads through the matching shape.
//
// Type is required whenever the parameter's value type can be described (everything
// except a void pointee). The invoker compares it with the parameter's expected type and
// refuses a null or mismatched Type rather than reinterpreting unrelated storage, so a
// double can never be read as a float.
//
// bIsConst records the access the caller granted: a const reference referent or a const
// pointer pointee. A mutable T& or T* parameter refuses a const argument, because the
// callee could otherwise write through storage the caller declared constant. A by-value
// parameter receives a copy, so it accepts either.
//
// Build arguments with MakeArgument(), which takes the type and shape from the C++
// declaration, or with FArgumentList::Add() for a deliberately raw descriptor.
struct FArgument
{
    const FTypeInfo* Type = nullptr;
    const void* Data = nullptr;
    EArgumentKind Kind = EArgumentKind::Value;
    bool bIsConst = false;
};

// The argument list for one invocation. The caller owns the storage each Data points
// at and must keep it alive for the duration of the call.
struct FArgumentList
{
    TArray<FArgument> Values;

    FArgumentList() = default;
    FArgumentList(std::initializer_list<FArgument> Init) : Values(Init) {}

    // Raw form for hand-built descriptors. The default is a value slot; a caller that
    // passes a pointer or a reference must set Kind (and bIsConst for a const argument)
    // so the invoker can validate the shape.
    void Add(
        const FTypeInfo* Type,
        const void* Data,
        EArgumentKind Kind = EArgumentKind::Value,
        bool bIsConst = false)
    {
        Values.Add(FArgument{ Type, Data, Kind, bIsConst });
    }

    void Add(const FArgument& Argument)
    {
        Values.Add(Argument);
    }

    int32_t Num() const { return Values.Num(); }

    const FArgument& operator[](int32_t Index) const { return Values[Index]; }
};

// Storage for a function's result.
//
// Data points at caller-owned storage. Its meaning follows the function's return
// metadata:
//   - void:              unused, may be null.
//   - value T:           uninitialized storage for one T. The invoker placement-news
//                        the result into it and sets bConstructed.
//   - T* / const T*:     storage for one pointer. The invoker writes the pointer.
//   - T& / const T&:     storage for one object pointer. The invoker writes the
//                        address of the referred object; it does not own it.
//
// bConstructed is set only for the value case, so a caller knows whether it has to
// run the type's destructor.
//
// A return slot is single-use while bConstructed is true. The invoker refuses to reuse
// a slot that still reports a constructed value instead of constructing a second value
// over the first. After the caller destroys the value through the return type's Destruct
// operation, it calls Reset() to make the slot reusable. Reset() deliberately does not
// destroy anything: clearing the flag without releasing the value would leak it, so that
// responsibility stays with the caller.
struct FReturnValue
{
    void* Data = nullptr;
    bool bConstructed = false;

    // Clears bConstructed. The caller must already have destroyed any value it owned
    // through the return type's Destruct operation before calling this.
    void Reset() { bConstructed = false; }
};

// The type-erased invocation entry point. Instance is the object the member
// function is called on; Arguments and ReturnValue are described above.
//
// Returns false when the call cannot be made safely: wrong argument count, missing
// storage, an argument whose Type disagrees with the parameter, or a signature the
// invoker does not support. A function whose Invoke is null is describable but not
// invokable.
//
// Exceptions do not cross this boundary. An implementation that throws is treated as a
// failed call: the invoker catches the exception, leaves the return slot unconstructed,
// and returns false. (A noexcept function that throws still terminates, as the language
// requires.) A consumer that needs the exception's identity must not route it through
// reflection.
using FInvokeFunction = bool (*)(void* Instance, const FArgumentList& Arguments, FReturnValue& ReturnValue);

// One reflected function.
//
// Name is the identity used by FindFunction. SourceOwnerName and SourceFunctionName
// are the authored tokens, kept for code generation; they are provenance, not identity.
//
// SourceSignature holds the exact member-pointer signature when the registration named
// an overload ("int32_t (FCalculator::*)(int32_t) const"). It is empty for a plain
// RREFLECT_FUNCTION. A descriptor with a signature can be re-emitted with the overload
// macro, where a bare member pointer would be ambiguous to the compiler.
//
// ReturnTypeName/ReturnType follow the same split as parameters. bReturnsVoid marks a
// void function, for which both are null. For a pointer or reference return, ReturnType
// is the pointee/referent value type and the matching flag says which shape the result
// storage holds.
struct FFunctionInfo
{
    FString Name;

    FString SourceOwnerName;
    FString SourceFunctionName;
    FString SourceSignature;

    const char* ReturnTypeName = nullptr;
    const FTypeInfo* ReturnType = nullptr;

    bool bReturnsVoid = false;
    bool bReturnsConst = false;
    bool bReturnsReference = false;
    bool bReturnsRValueReference = false;
    bool bReturnsPointer = false;

    // True for a const member function: the invoker calls it through a const instance.
    bool bIsConst = false;

    TArray<FParameterInfo> Parameters;

    // Null when the function is describable but its signature is not invokable yet.
    FInvokeFunction Invoke = nullptr;

    // Null when Invoke is set. When the invocation layer does not support the signature,
    // this names the first unsupported part, so a consumer can explain why without
    // re-deriving the signature traits. Hand-built descriptors may leave it null.
    const char* NonInvokableReason = nullptr;

    bool IsInvokable() const { return Invoke != nullptr; }

    // Checked entry points. Prefer these to calling Invoke directly: a function that is
    // described but not invokable (Invoke == null) simply reports failure instead of crashing.
    //
    // Instance is the address of the type the function was registered on (TOwner), never the
    // address of one of its bases.
    bool Call(void* Instance, const FArgumentList& Arguments, FReturnValue& ReturnValue) const
    {
        return Invoke != nullptr && Invoke(Instance, Arguments, ReturnValue);
    }

    // For an instance the caller only holds by const: only const-qualified functions may run.
    bool CallConst(const void* Instance, const FArgumentList& Arguments, FReturnValue& ReturnValue) const
    {
        return bIsConst && Call(const_cast<void*>(Instance), Arguments, ReturnValue);
    }

    const FParameterInfo* FindParameter(const char* ParameterName) const
    {
        if (!ParameterName)
        {
            return nullptr;
        }

        for (const FParameterInfo& Parameter : Parameters)
        {
            if (Parameter.Name == ParameterName)
            {
                return &Parameter;
            }
        }
        return nullptr;
    }
};