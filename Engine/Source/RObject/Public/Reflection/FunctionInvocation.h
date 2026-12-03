#pragma once
#include "Reflection/FunctionInfo.h"
#include "Reflection/ReflectionRegistry.h"
#include "Reflection/TypeInfo.h"
#include "Templates/TypeName.h"
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

inline bool FFunctionInfo::DestroyReturnValue(FReturnValue& Value) const
{
    if (!Value.bConstructed) return true;
    if (!ReturnTypeName) return false;

    // Resolve by the stable name first. Never dereference a caller-supplied ReturnType
    // pointer until the registry has independently established the matching descriptor.
    const FTypeInfo* ResolvedType = FReflectionRegistry::Get().FindType(ReturnTypeName);
    if (!ResolvedType || (ReturnType && ReturnType != ResolvedType))
    {
        return false;
    }
    return DestroyReturnValue(Value, *ResolvedType);
}

inline bool FFunctionInfo::DestroyReturnValue(FReturnValue& Value, const FTypeInfo& ValueType) const
{
    if (!Value.bConstructed) return true;
    if (bReturnsVoid || bReturnsPointer || bReturnsReference || !Value.Data ||
        (ReturnType && ReturnType != &ValueType) ||
        (ReturnTypeName && std::strcmp(ReturnTypeName, ValueType.Name.CStr()) != 0) ||
        !ValueType.Operations.Destruct)
    {
        return false;
    }
    ValueType.Operations.Destruct(Value.Data);
    Value.bConstructed = false;
    return true;
}

// ==============================================================================
// Building and invoking reflected member functions
//
// MakeFunction<TOwner, &TOwner::Function> inspects the real C++ signature and fills
// an FFunctionInfo. The compiler supplies parameter types, count, return type,
// constness and pointer/reference qualifiers; the registration site only supplies
// the display name and, optionally, parameter names.
//
// The invoker is a template instantiated once per function. It is the only place
// that knows the real signature. FFunctionInfo::Invoke points at it, so the
// reflection registry and every consumer see one type-erased entry point.
//
// Supported signatures are deliberately limited for the first stage:
//   - non-static member functions, const or non-const, optionally noexcept;
//   - parameters passed by value (copy-constructible), by non-const 'T&', by
//     'const T&', or as 'T*' / 'const T*' / 'void*' / 'const void*';
//   - returns void, a value, a pointer, or an lvalue reference.
//
// An rvalue reference parameter or return, an array, a function pointer, or a
// move-only by-value parameter is still *describable*; MakeFunction leaves Invoke
// null for it. That keeps metadata honest without pretending the call layer supports
// every signature on day one.
//
// Exceptions are contained here. A reflected function runs inside a catch-all in the
// invoker, so a throwing implementation reports a failed call instead of unwinding
// through code that only knows FInvokeFunction. The return slot is left unconstructed
// in that case; a caller may retry once it has released any value it already owned.
// ==============================================================================

namespace FunctionReflectionDetail
{
    template <std::size_t Index, typename... TTypes>
    struct TTypeAt;

    template <typename T, typename... TRest>
    struct TTypeAt<0, T, TRest...>
    {
        using Type = T;
    };

    template <std::size_t Index, typename T, typename... TRest>
    struct TTypeAt<Index, T, TRest...> : TTypeAt<Index - 1, TRest...>
    {
    };

    // 'const T&' -> T, 'const T*' -> T, 'T&&' -> T. Top-level cv is removed; the
    // pointee/referent constness is recorded separately in a flag.
    template <typename T>
    using TValueTypeOf = std::remove_cv_t<
        std::remove_pointer_t<std::remove_cv_t<std::remove_reference_t<T>>>>;

    template <typename T>
    constexpr bool IsDescribableValueType()
    {
        return !std::is_void_v<T> && !std::is_array_v<T> && !std::is_function_v<T>;
    }

    template <typename TParam>
    FParameterInfo MakeParameterInfo()
    {
        using TNoReference = std::remove_reference_t<TParam>;
        using TValue = TValueTypeOf<TParam>;

        FParameterInfo Info;
        Info.bIsReference = std::is_reference_v<TParam>;
        Info.bIsRValueReference = std::is_rvalue_reference_v<TParam>;
        Info.bIsPointer = std::is_pointer_v<std::remove_cv_t<TNoReference>>;
        Info.bIsPointerConst = Info.bIsPointer && std::is_const_v<TNoReference>;
        Info.bIsConst = Info.bIsPointer
            ? std::is_const_v<std::remove_pointer_t<std::remove_cv_t<TNoReference>>>
            : std::is_const_v<TNoReference>;

        if constexpr (IsDescribableValueType<TValue>())
        {
            Info.TypeName = QualifiedTypeName<TValue>();
        }

        return Info;
    }

    template <typename TReturn>
    const char* ReturnTypeName()
    {
        using TValue = TValueTypeOf<TReturn>;
        if constexpr (IsDescribableValueType<TValue>())
        {
            return QualifiedTypeName<TValue>();
        }
        else
        {
            return nullptr;
        }
    }

    template <typename TParam>
    constexpr bool IsSupportedParameter()
    {
        using TNoReference = std::remove_reference_t<TParam>;

        if constexpr (std::is_rvalue_reference_v<TParam>)
        {
            return false;
        }
        else if constexpr (std::is_lvalue_reference_v<TParam> &&
                           std::is_pointer_v<std::remove_cv_t<TNoReference>>)
        {
            using TPointee = std::remove_pointer_t<std::remove_cv_t<TNoReference>>;
            if constexpr (std::is_void_v<TPointee>)
            {
                return true;
            }
            else
            {
                return std::is_object_v<std::remove_cv_t<TPointee>> &&
                    !std::is_array_v<std::remove_cv_t<TPointee>> &&
                    !std::is_function_v<TPointee>;
            }
        }
        else if constexpr (std::is_lvalue_reference_v<TParam>)
        {
            using TValue = std::remove_cv_t<TNoReference>;
            return std::is_object_v<TValue> && !std::is_array_v<TValue> && !std::is_function_v<TValue>;
        }
        else if constexpr (std::is_pointer_v<TNoReference>)
        {
            using TPointee = std::remove_pointer_t<TNoReference>;
            if constexpr (std::is_void_v<TPointee>)
            {
                return true;
            }
            else
            {
                return std::is_object_v<std::remove_cv_t<TPointee>> &&
                    !std::is_array_v<std::remove_cv_t<TPointee>> &&
                    !std::is_function_v<TPointee>;
            }
        }
        else
        {
            return std::is_object_v<TNoReference> &&
                !std::is_array_v<TNoReference> &&
                !std::is_function_v<TNoReference> &&
                std::is_copy_constructible_v<TNoReference>;
        }
    }

    template <typename TReturn>
    constexpr bool IsSupportedReturn()
    {
        if constexpr (std::is_void_v<TReturn>)
        {
            return true;
        }
        else if constexpr (std::is_rvalue_reference_v<TReturn>)
        {
            return false;
        }
        else if constexpr (std::is_lvalue_reference_v<TReturn>)
        {
            using TValue = std::remove_cv_t<std::remove_reference_t<TReturn>>;
            return std::is_object_v<TValue> && !std::is_array_v<TValue>;
        }
        else if constexpr (std::is_pointer_v<TReturn>)
        {
            using TPointee = std::remove_pointer_t<TReturn>;
            if constexpr (std::is_void_v<TPointee>)
            {
                return true;
            }
            else
            {
                return std::is_object_v<std::remove_cv_t<TPointee>> &&
                    !std::is_array_v<std::remove_cv_t<TPointee>> &&
                    !std::is_function_v<TPointee>;
            }
        }
        else
        {
            return std::is_object_v<TReturn> && !std::is_array_v<TReturn> && !std::is_function_v<TReturn>;
        }
    }

    // Why a return type is outside the invoker's supported set. Only called when
    // IsSupportedReturn<TReturn>() is false, so every branch names a real limitation.
    template <typename TReturn>
    constexpr const char* ReturnReason()
    {
        if constexpr (std::is_rvalue_reference_v<TReturn>)
        {
            return "rvalue-reference return";
        }
        else if constexpr (std::is_lvalue_reference_v<TReturn>)
        {
            return "unsupported reference return";
        }
        else if constexpr (std::is_pointer_v<TReturn>)
        {
            return "unsupported pointer return";
        }
        else
        {
            return "unsupported return type";
        }
    }

    // Why one parameter is outside the invoker's supported set, or null when it is
    // supported. Mirrors IsSupportedParameter() branch for branch so the reason and the
    // decision cannot drift apart.
    template <typename TParam>
    constexpr const char* ParameterReason()
    {
        using TNoReference = std::remove_reference_t<TParam>;

        if constexpr (std::is_rvalue_reference_v<TParam>)
        {
            return "rvalue-reference parameter";
        }
        else if constexpr (std::is_lvalue_reference_v<TParam> &&
                           std::is_pointer_v<std::remove_cv_t<TNoReference>>)
        {
            using TPointee = std::remove_pointer_t<std::remove_cv_t<TNoReference>>;
            if constexpr (std::is_void_v<TPointee>)
            {
                return nullptr;
            }
            else
            {
                return (std::is_object_v<std::remove_cv_t<TPointee>> &&
                        !std::is_array_v<std::remove_cv_t<TPointee>> &&
                        !std::is_function_v<TPointee>)
                    ? nullptr
                    : "unsupported pointer-reference parameter";
            }
        }
        else if constexpr (std::is_lvalue_reference_v<TParam>)
        {
            using TValue = std::remove_cv_t<TNoReference>;
            return (std::is_object_v<TValue> && !std::is_array_v<TValue> && !std::is_function_v<TValue>)
                ? nullptr
                : "unsupported reference parameter";
        }
        else if constexpr (std::is_pointer_v<TNoReference>)
        {
            using TPointee = std::remove_pointer_t<TNoReference>;
            if constexpr (std::is_void_v<TPointee>)
            {
                return nullptr;
            }
            else
            {
                return (std::is_object_v<std::remove_cv_t<TPointee>> &&
                        !std::is_array_v<std::remove_cv_t<TPointee>> &&
                        !std::is_function_v<TPointee>)
                    ? nullptr
                    : "unsupported pointer parameter";
            }
        }
        else
        {
            return (std::is_object_v<TNoReference> &&
                    !std::is_array_v<TNoReference> &&
                    !std::is_function_v<TNoReference> &&
                    std::is_copy_constructible_v<TNoReference>)
                ? nullptr
                : "by-value parameter that is not copy-constructible";
        }
    }

    template <typename... TParams>
    constexpr const char* FirstUnsupportedParameterReason()
    {
        const char* Result = nullptr;
        ((Result = Result ? Result : ParameterReason<TParams>()), ...);
        return Result;
    }

    template <bool bConstMember, typename TReturn, typename TDeclaringClass, typename... TParams>
    struct TMemberFunctionTraitsBase
    {
        using TReturnType = TReturn;
        using TClass = TDeclaringClass;

        static constexpr bool bIsConst = bConstMember;
        static constexpr std::size_t ParameterCount = sizeof...(TParams);

        static constexpr bool bReturnsVoid = std::is_void_v<TReturnType>;
        static constexpr bool bReturnsConst =
            std::is_const_v<std::remove_pointer_t<std::remove_reference_t<TReturnType>>>;
        static constexpr bool bReturnsReference = std::is_reference_v<TReturnType>;
        static constexpr bool bReturnsRValueReference = std::is_rvalue_reference_v<TReturnType>;
        static constexpr bool bReturnsPointer =
            std::is_pointer_v<std::remove_reference_t<TReturnType>>;

        static constexpr bool bInvokable =
            IsSupportedReturn<TReturnType>() && (IsSupportedParameter<TParams>() && ...);

        static constexpr const char* NonInvokableReason()
        {
            if constexpr (!IsSupportedReturn<TReturnType>())
            {
                return ReturnReason<TReturnType>();
            }
            else
            {
                return FirstUnsupportedParameterReason<TParams...>();
            }
        }

        template <std::size_t Index>
        using TParam = typename TTypeAt<Index, TParams...>::Type;

        static TArray<FParameterInfo> MakeParameters()
        {
            TArray<FParameterInfo> Parameters;
            (Parameters.Add(MakeParameterInfo<TParams>()), ...);
            return Parameters;
        }

        static const char* ReturnTypeName()
        {
            return FunctionReflectionDetail::ReturnTypeName<TReturnType>();
        }
    };
}

namespace FunctionReflectionDetail
{
    template <typename>
    inline constexpr bool TAlwaysFalse = false;
}

// Anything that is not a pointer to a non-static member function of a supported shape lands
// here, so the error names the problem instead of reporting an incomplete type.
template <typename TFunctionPointer>
struct TMemberFunctionTraits
{
    static_assert(FunctionReflectionDetail::TAlwaysFalse<TFunctionPointer>,
        "A reflected function must be a pointer to a non-static member function, optionally const "
        "and/or noexcept. Volatile, ref-qualified and C-variadic member functions are not supported. "
        "For an overloaded name, cast to the exact signature.");
};

template <typename TReturn, typename TClass, typename... TParams>
struct TMemberFunctionTraits<TReturn (TClass::*)(TParams...)>
    : FunctionReflectionDetail::TMemberFunctionTraitsBase<false, TReturn, TClass, TParams...>
{
};

template <typename TReturn, typename TClass, typename... TParams>
struct TMemberFunctionTraits<TReturn (TClass::*)(TParams...) const>
    : FunctionReflectionDetail::TMemberFunctionTraitsBase<true, TReturn, TClass, TParams...>
{
};

template <typename TReturn, typename TClass, typename... TParams>
struct TMemberFunctionTraits<TReturn (TClass::*)(TParams...) noexcept>
    : FunctionReflectionDetail::TMemberFunctionTraitsBase<false, TReturn, TClass, TParams...>
{
};

template <typename TReturn, typename TClass, typename... TParams>
struct TMemberFunctionTraits<TReturn (TClass::*)(TParams...) const noexcept>
    : FunctionReflectionDetail::TMemberFunctionTraitsBase<true, TReturn, TClass, TParams...>
{
};

namespace FunctionReflectionDetail
{
    template <typename TParam>
    bool CheckArgument(const FArgument& Argument)
    {
        if (!Argument.Data)
        {
            return false;
        }

        using TNoReference = std::remove_reference_t<TParam>;
        using TValue = TValueTypeOf<TParam>;

        if constexpr (IsDescribableValueType<TValue>())
        {
            // The type is mandatory: an untyped argument would be reinterpreted as TValue
            // without any check (a double read as a float, for example). Build arguments with
            // MakeArgument() so the type always comes from the registry.
            if (!Argument.Type ||
                std::strcmp(Argument.Type->Name.CStr(), QualifiedTypeName<TValue>()) != 0)
            {
                return false;
            }
        }

        // The shape is as important as the type: an FObject value and an FObject* share the
        // FObject type, but only one of them is pointer storage. Check the representation
        // before GetArgument() reads through Data.
        if constexpr (std::is_lvalue_reference_v<TParam> &&
                      std::is_pointer_v<std::remove_cv_t<TNoReference>>)
        {
            // A pointer reference aliases the caller's pointer object. Its storage shape is
            // still Pointer, but pointee constness must match exactly: T*& cannot bind to
            // const T*& because doing so could write a const pointer into a mutable pointer.
            if (Argument.Kind != EArgumentKind::Pointer)
            {
                return false;
            }

            using TPointer = TNoReference;
            using TPointee = std::remove_pointer_t<std::remove_cv_t<TPointer>>;
            if (Argument.bIsConst != std::is_const_v<TPointee>)
            {
                return false;
            }
            // Adding top-level const is safe; removing it is not.
            if constexpr (!std::is_const_v<TPointer>)
            {
                if (Argument.bIsPointerConst) return false;
            }
            return true;
        }
        else if constexpr (std::is_pointer_v<std::remove_cv_t<TNoReference>>)
        {
            if (Argument.Kind != EArgumentKind::Pointer)
            {
                return false;
            }

            // A mutable pointee cannot be supplied through a const pointer: the callee would
            // be allowed to write through storage the caller declared read-only.
            using TPointee = std::remove_pointer_t<TNoReference>;
            if constexpr (!std::is_const_v<TPointee>)
            {
                if (Argument.bIsConst)
                {
                    return false;
                }
            }
            return true;
        }
        else if constexpr (std::is_lvalue_reference_v<TParam>)
        {
            if (Argument.Kind != EArgumentKind::Reference)
            {
                return false;
            }

            // Same rule for a mutable T&: a genuinely const object must not become writable
            // through the type-erased boundary.
            using TReferent = std::remove_reference_t<TParam>;
            if constexpr (!std::is_const_v<TReferent>)
            {
                if (Argument.bIsConst)
                {
                    return false;
                }
            }
            return true;
        }
        else if constexpr (!std::is_reference_v<TParam>)
        {
            // By value: the invoker copies, so either a value slot or a reference slot is
            // safe. A pointer slot is not: Data would point at a pointer variable, not at a T.
            return Argument.Kind == EArgumentKind::Value ||
                Argument.Kind == EArgumentKind::Reference;
        }
        else
        {
            // Rvalue references are describable but not invokable. This branch is unreachable
            // for an invokable signature; keep it false if that ever changes.
            return false;
        }
    }

    template <typename TParam>
    decltype(auto) GetArgument(const FArgument& Argument)
    {
        using TNoReference = std::remove_reference_t<TParam>;

        if constexpr (std::is_lvalue_reference_v<TParam> &&
                      std::is_pointer_v<std::remove_cv_t<TNoReference>>)
        {
            // Preserve top-level pointer constness for T* const&.
            return *static_cast<TNoReference*>(const_cast<void*>(Argument.Data));
        }
        else if constexpr (std::is_lvalue_reference_v<TParam>)
        {
            using TValue = std::remove_reference_t<TParam>;
            if constexpr (std::is_const_v<TValue>)
            {
                return *static_cast<const std::remove_const_t<TValue>*>(Argument.Data);
            }
            else
            {
                return *static_cast<TValue*>(const_cast<void*>(Argument.Data));
            }
        }
        else if constexpr (std::is_pointer_v<TNoReference>)
        {
            // The argument points at the pointer value, so read the pointer out of it.
            return *static_cast<const TNoReference*>(Argument.Data);
        }
        else
        {
            return *static_cast<const TNoReference*>(Argument.Data);
        }
    }

    template <auto FunctionPointer, typename TObject, typename... TArgs>
    bool CallAndStore(TObject& Object, FReturnValue& ReturnValue, TArgs&&... Args)
    {
        using TTraits = TMemberFunctionTraits<std::remove_cv_t<decltype(FunctionPointer)>>;
        using TReturn = typename TTraits::TReturnType;

        if constexpr (std::is_void_v<TReturn>)
        {
            (Object.*FunctionPointer)(std::forward<TArgs>(Args)...);
            return true;
        }
        else if constexpr (std::is_lvalue_reference_v<TReturn>)
        {
            if (!ReturnValue.Data)
            {
                return false;
            }

            auto&& Result = (Object.*FunctionPointer)(std::forward<TArgs>(Args)...);
            using TValue = std::remove_reference_t<TReturn>;
            if constexpr (std::is_const_v<TValue>)
            {
                *static_cast<const void**>(ReturnValue.Data) = static_cast<const void*>(std::addressof(Result));
            }
            else
            {
                *static_cast<void**>(ReturnValue.Data) = static_cast<void*>(std::addressof(Result));
            }
            return true;
        }
        else if constexpr (std::is_pointer_v<TReturn>)
        {
            if (!ReturnValue.Data)
            {
                return false;
            }

            *static_cast<TReturn*>(ReturnValue.Data) =
                (Object.*FunctionPointer)(std::forward<TArgs>(Args)...);
            return true;
        }
        else
        {
            if (!ReturnValue.Data || ReturnValue.bConstructed)
            {
                return false;
            }

            ::new (ReturnValue.Data) TReturn((Object.*FunctionPointer)(std::forward<TArgs>(Args)...));
            ReturnValue.bConstructed = true;
            return true;
        }
    }

    template <typename TOwner, auto FunctionPointer, std::size_t... Indices>
    bool InvokeWithIndices(
        void* Instance,
        const FArgumentList& Arguments,
        FReturnValue& ReturnValue,
        std::index_sequence<Indices...>)
    {
        using TTraits = TMemberFunctionTraits<std::remove_cv_t<decltype(FunctionPointer)>>;
        using TClass = typename TTraits::TClass;

        if (!(CheckArgument<typename TTraits::template TParam<Indices>>(
                Arguments[static_cast<int32_t>(Indices)]) && ...))
        {
            return false;
        }

        // Instance is the address of TOwner, the type the function was registered on. Go
        // through TOwner so the compiler applies the base-subobject offset when the function
        // is declared on a base that does not sit at offset zero (multiple inheritance).
        if constexpr (TTraits::bIsConst)
        {
            const TClass* Object = static_cast<const TClass*>(static_cast<const TOwner*>(Instance));
            return CallAndStore<FunctionPointer>(
                *Object,
                ReturnValue,
                GetArgument<typename TTraits::template TParam<Indices>>(
                    Arguments[static_cast<int32_t>(Indices)])...
            );
        }
        else
        {
            TClass* Object = static_cast<TClass*>(static_cast<TOwner*>(Instance));
            return CallAndStore<FunctionPointer>(
                *Object,
                ReturnValue,
                GetArgument<typename TTraits::template TParam<Indices>>(
                    Arguments[static_cast<int32_t>(Indices)])...
            );
        }
    }
}

// The single type-erased entry point for one member function. The template knows the
// real signature; everything outside sees only FInvokeFunction.
template <typename TOwner, auto FunctionPointer>
bool InvokeMemberFunction(void* Instance, const FArgumentList& Arguments, FReturnValue& ReturnValue)
{
    using TTraits = TMemberFunctionTraits<std::remove_cv_t<decltype(FunctionPointer)>>;

    if constexpr (!TTraits::bInvokable)
    {
        return false;
    }
    else
    {
        if (!Instance || Arguments.Num() != static_cast<int32_t>(TTraits::ParameterCount))
        {
            return false;
        }

        // A slot that still reports a constructed value is not reusable. Refuse instead of
        // writing a second result over the first; the caller releases the value and calls
        // FReturnValue::Reset() before trying again.
        if (ReturnValue.bConstructed)
        {
            return false;
        }

        // Contain exceptions at the type-erased boundary: a caller that only sees
        // FInvokeFunction cannot know which exception types a reflected body may throw.
        // A throw is reported as a failed call. If a value return's copy constructor
        // throws, placement new did not complete, so bConstructed stays false and the
        // caller owns no value.
        try
        {
            return FunctionReflectionDetail::InvokeWithIndices<TOwner, FunctionPointer>(
                Instance,
                Arguments,
                ReturnValue,
                std::make_index_sequence<TTraits::ParameterCount>{}
            );
        }
        catch (...)
        {
            return false;
        }
    }
}

// Describes one member function of TOwner. The pointer may name a function inherited
// from a base; TMemberFunctionTraits records the declaring class, and the invoker
// performs the derived-to-base adjustment. Metadata is always produced, even when the
// signature is outside the invoker's supported set (Invoke stays null in that case).
//
// Parameter names are optional. Pass one name per parameter after the source tokens;
// an empty list leaves every Name empty for the code generator to fill in.
template <typename TOwner, auto FunctionPointer, typename... TParameterNames>
FFunctionInfo MakeFunction(
    const char* FunctionName,
    const char* SourceOwnerName,
    const char* SourceFunctionName,
    TParameterNames... ParameterNames)
{
    using TTraits = TMemberFunctionTraits<std::remove_cv_t<decltype(FunctionPointer)>>;
    using TDeclaringClass = typename TTraits::TClass;

    static_assert(std::is_class_v<TOwner>, "A reflected function owner must be a class or struct.");
    static_assert(std::is_base_of_v<TDeclaringClass, TOwner>,
        "The reflected function must be declared by the owner or one of its bases.");
    static_assert(std::is_convertible_v<TOwner*, TDeclaringClass*>,
        "The function's class must be a public, unambiguous base of the reflected owner.");
    static_assert(sizeof...(TParameterNames) == 0 ||
                  sizeof...(TParameterNames) == TTraits::ParameterCount,
        "Pass one parameter name per parameter, or none at all.");
    static_assert((std::is_convertible_v<TParameterNames, const char*> && ...),
        "Parameter names must be C strings.");

    FFunctionInfo Info;
    Info.Name = FunctionName;
    Info.SourceOwnerName = SourceOwnerName;
    Info.SourceFunctionName = SourceFunctionName;
    Info.ReturnTypeName = TTraits::ReturnTypeName();
    Info.bReturnsVoid = TTraits::bReturnsVoid;
    Info.bReturnsConst = TTraits::bReturnsConst;
    Info.bReturnsReference = TTraits::bReturnsReference;
    Info.bReturnsRValueReference = TTraits::bReturnsRValueReference;
    Info.bReturnsPointer = TTraits::bReturnsPointer;
    Info.bIsConst = TTraits::bIsConst;
    Info.Parameters = TTraits::MakeParameters();

    if constexpr (sizeof...(TParameterNames) > 0)
    {
        const char* Names[] = { ParameterNames... };
        for (std::size_t Index = 0; Index < sizeof...(TParameterNames); ++Index)
        {
            Info.Parameters[static_cast<int32_t>(Index)].Name = Names[Index];
        }
    }

    if constexpr (TTraits::bInvokable)
    {
        Info.Invoke = &InvokeMemberFunction<TOwner, FunctionPointer>;
    }
    else
    {
        Info.NonInvokableReason = TTraits::NonInvokableReason();
    }

    return Info;
}

// Describes a function that TOwner declares itself. This is what the in-class
// RREFLECT_FUNCTION forms use: a class lists the functions it declares, and a subclass finds
// inherited ones through FClassInfo::FindFunction's super-class walk instead of carrying copies.
template <typename TOwner, auto FunctionPointer, typename... TParameterNames>
FFunctionInfo MakeOwnedFunction(
    const char* FunctionName,
    const char* SourceOwnerName,
    const char* SourceFunctionName,
    TParameterNames... ParameterNames)
{
    using TTraits = TMemberFunctionTraits<std::remove_cv_t<decltype(FunctionPointer)>>;
    static_assert(std::is_same_v<typename TTraits::TClass, TOwner>,
        "An in-class RREFLECT_FUNCTION must name a function this class declares. An inherited "
        "function is found through the super-class chain and is not registered again.");

    return MakeFunction<TOwner, FunctionPointer>(
        FunctionName, SourceOwnerName, SourceFunctionName, ParameterNames...);
}

// Describes one overload selected by an explicit member-pointer signature. The signature
// tokens are recorded on the descriptor so code generation can re-emit the same selection
// instead of a bare member pointer, which the compiler would find ambiguous.
template <typename TOwner, auto FunctionPointer>
FFunctionInfo MakeOverloadFunction(
    const char* FunctionName,
    const char* SourceOwnerName,
    const char* SourceFunctionName,
    const char* SourceSignature)
{
    FFunctionInfo Info = MakeFunction<TOwner, FunctionPointer>(
        FunctionName, SourceOwnerName, SourceFunctionName);
    Info.SourceSignature = SourceSignature;
    return Info;
}

// In-class overload form: the signature must name a function TOwner declares itself.
template <typename TOwner, auto FunctionPointer>
FFunctionInfo MakeOwnedOverloadFunction(
    const char* FunctionName,
    const char* SourceOwnerName,
    const char* SourceFunctionName,
    const char* SourceSignature)
{
    using TTraits = TMemberFunctionTraits<std::remove_cv_t<decltype(FunctionPointer)>>;
    static_assert(std::is_same_v<typename TTraits::TClass, TOwner>,
        "An in-class RREFLECT_FUNCTION_OVERLOAD must name a function this class declares.");

    return MakeOverloadFunction<TOwner, FunctionPointer>(
        FunctionName, SourceOwnerName, SourceFunctionName, SourceSignature);
}

// Builds one call-site argument whose Type and shape come from the C++ declaration. Pass the
// value exactly as the parameter takes it:
//
//     float Amount = 25.0f;
//     FArgumentList Args;
//     Args.Add(MakeArgument(Amount));          // float, const float&, float& parameters
//
//     RObject* Target = ...;
//     Args.Add(MakeArgument(Target));          // RObject* / const RObject* parameters
//
// For a pointer or pointer-reference parameter the argument points at the pointer variable,
// Kind is Pointer, and Type is the pointee type. For an object it points at the object, Kind
// is Reference, and bIsConst records whether the caller's object is const. Pointer arguments
// also record top-level pointer constness for reference binding. Type is null when the value
// type is not registered; Invoke refuses such an argument. Temporaries are rejected because
// the argument storage must outlive the call.
template <typename T>
FArgument MakeArgument(T&& Value)
{
    static_assert(std::is_lvalue_reference_v<T>,
        "MakeArgument() takes an lvalue: the argument storage must outlive the call. "
        "Store the value in a named variable first.");

    using TStorage = std::remove_reference_t<T>;
    using TPlain = std::remove_cv_t<TStorage>;
    using TValue = FunctionReflectionDetail::TValueTypeOf<TPlain>;

    FArgument Argument;
    Argument.Data = std::addressof(Value);

    if constexpr (std::is_pointer_v<TPlain>)
    {
        Argument.Kind = EArgumentKind::Pointer;
        Argument.bIsConst = std::is_const_v<std::remove_pointer_t<TPlain>>;
        Argument.bIsPointerConst = std::is_const_v<TStorage>;
    }
    else
    {
        Argument.Kind = EArgumentKind::Reference;
        Argument.bIsConst = std::is_const_v<TStorage>;
    }

    if constexpr (FunctionReflectionDetail::IsDescribableValueType<TValue>())
    {
        Argument.Type = FReflectionRegistry::Get().FindType<TValue>();
    }
    return Argument;
}

