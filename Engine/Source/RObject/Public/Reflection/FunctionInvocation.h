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
    using TValueTypeOf = std::remove_cv_t<std::remove_pointer_t<std::remove_reference_t<T>>>;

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
        Info.bIsPointer = std::is_pointer_v<TNoReference>;
        Info.bIsConst = std::is_const_v<std::remove_pointer_t<TNoReference>>;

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
        else if constexpr (std::is_lvalue_reference_v<TParam>)
        {
            using TValue = std::remove_cv_t<TNoReference>;
            return std::is_object_v<TValue> && !std::is_array_v<TValue>;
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

        return true;
    }

    template <typename TParam>
    decltype(auto) GetArgument(const FArgument& Argument)
    {
        using TNoReference = std::remove_reference_t<TParam>;

        if constexpr (std::is_lvalue_reference_v<TParam>)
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
            if (!ReturnValue.Data)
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

        return FunctionReflectionDetail::InvokeWithIndices<TOwner, FunctionPointer>(
            Instance,
            Arguments,
            ReturnValue,
            std::make_index_sequence<TTraits::ParameterCount>{}
        );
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

// Builds one call-site argument whose Type comes from the registry. Pass the value exactly as
// the parameter takes it:
//
//     float Amount = 25.0f;
//     FArgumentList Args;
//     Args.Add(MakeArgument(Amount));          // float, const float&, float& parameters
//
//     RObject* Target = ...;
//     Args.Add(MakeArgument(Target));          // RObject* / const RObject* parameters
//
// For a pointer parameter the argument points at the pointer variable, and Type is the pointee
// type. Type is null when that type is not registered; Invoke refuses such an argument. A
// temporary is rejected at compile time because the argument must outlive the call.
template <typename T>
FArgument MakeArgument(const T& Value)
{
    using TValue = FunctionReflectionDetail::TValueTypeOf<T>;

    FArgument Argument;
    Argument.Data = &Value;
    if constexpr (FunctionReflectionDetail::IsDescribableValueType<TValue>())
    {
        Argument.Type = FReflectionRegistry::Get().FindType<TValue>();
    }
    return Argument;
}

template <typename T>
FArgument MakeArgument(const T&&) = delete;

