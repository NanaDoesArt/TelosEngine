#pragma once
#include "ReflectionAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "PropertyInfo.h"
#include "TypeInfo.h"
#include "FunctionInvocation.h"
#include "ReflectionRegistry.h"
#include "Templates/TypeName.h"
#include <initializer_list>
#include <utility>
#include <type_traits>
#include <cstdint>
#include <concepts>

class FArchive;

// Clang-only member annotations consumed by TelosReflectionHeaderTool.
// Type-prefix macros (RCLASS/RSTRUCT) are read from active preprocessor expansions.
// None of these markers alter the runtime ABI.
#if defined(__clang__)
    #define RPROPERTY(...) __attribute__((annotate("Telos.Reflection.Property", #__VA_ARGS__)))
    #define RFUNCTION(...) __attribute__((annotate("Telos.Reflection.Function", #__VA_ARGS__)))
#else
    #define RPROPERTY(...)
    #define RFUNCTION(...)
#endif
// Type-level metadata is read from the active macro invocation by HeaderTool.
// These declaration-prefix markers must not inject attributes before class/struct.
#define RSTRUCT(...)
#define RENUM(...)

namespace TypeRegistrationDetail
{
    template <typename T>
    bool SerializeCustomValue(FArchive& Archive, void* Value)
    {
        return Value && static_cast<bool>(static_cast<T*>(Value)->Serialize(Archive));
    }

    template <typename T>
    constexpr bool HasCustomValueSerializer()
    {
        return requires(T& Value, FArchive& Archive)
        {
            { Value.Serialize(Archive) } -> std::convertible_to<bool>;
        };
    }

    template <typename T>
    void SetCustomValueSerializer(FTypeInfo& Info, ETypeKind Kind)
    {
        if (Kind == ETypeKind::Struct)
        {
            if constexpr (HasCustomValueSerializer<T>())
                Info.SerializeCustom = &SerializeCustomValue<T>;
        }
    }
}

// The HeaderTool specializes this access shim in the owning module's generated source.
// Reflected classes (and RSTRUCT types that opt into GENERATED()) friend the template so
// private/protected members can be described without making them public API.
template <typename TReflectedType>
struct TGeneratedReflectionAccess;

// ==============================================================================
// Developer-facing type registration
//
// The registry is not meant to be fed hand-built FTypeInfo by every author: that is the
// property of the registration layer. These helpers are the intended path from ordinary C++
// declarations to a registered descriptor:
//
//     struct FCharacterData
//     {
//         FTransformData Transform;
//         float Health;
//     };
//
//     RREFLECT_TYPE_WITH_PROPERTIES(
//         FCharacterData,
//         "Game_Telos",
//         ETypeKind::Struct,
//         RREFLECT_PROPERTY(FCharacterData, Transform, "Transform"),
//         RREFLECT_PROPERTY(FCharacterData, Health, "Health")
//     );
//
// Ordinary C++ types never inherit from RObject here: they are registered as Struct.
// An RObject subclass reaches this same machinery through its RCLASS registrar, which
// contributes the type as ETypeKind::Class and then registers the object-runtime record
// that points at the resulting FTypeInfo. There is no second type description.
//
// The property macros take the owner type, a pointer to one of its members, and the
// consumer-facing property name. The member pointer is the source of truth for the type
// and for read-only state, exactly like TMemberProperty describes it; MakeProperty turns
// the member pointer into a ready FPropertyInfo before the type registration runs.
// ==============================================================================

// One reflected property of TOwner: the named member at MemberName. The member pointer
// carries the member type (as the registry sees it, with cv-qualifiers stripped) and the
// constness of the member; MakeProperty produces the FPropertyInfo the registry consumes.
//
// The macro also records the exact tokens the author wrote, so ReflectionCodegen can
// re-emit this declaration. They are provenance, not identity: renaming the display name
// does not change the member, and the registry never reads the tokens.
// Build an enum entry without narrowing unsigned values. HeaderTool-generated
// registration uses this helper for each enumerator, including aliases.
template <typename TEnum>
FEnumValueInfo MakeEnumValue(const char* Name, TEnum Value)
{
    static_assert(std::is_enum_v<TEnum>, "MakeEnumValue requires an enum type.");
    using TUnderlying = std::underlying_type_t<TEnum>;
    using TUnsigned = std::make_unsigned_t<TUnderlying>;
    FEnumValueInfo Result;
    Result.Name = Name ? Name : "";
    const TUnderlying UnderlyingValue = static_cast<TUnderlying>(Value);
    Result.ValueBits = static_cast<uint64_t>(static_cast<TUnsigned>(UnderlyingValue));
    if constexpr (std::is_signed_v<TUnderlying>)
        Result.SignedValue = static_cast<int64_t>(UnderlyingValue);
    Result.bIsSigned = std::is_signed_v<TUnderlying>;
    return Result;
}

#define RREFLECT_PROPERTY(TYPE, MemberName, PropertyName) \
    MakeProperty<TYPE, &TYPE::MemberName>(PropertyName, #TYPE, #MemberName)

// One reflected property that names another live engine object. The member must be a
// non-const pointer (RObject* or a pointer to a subclass). Marking it explicitly is what
// lets visitation follow it: ETypeKind::Class on the member type is not a reference signal.
#define RREFLECT_PROPERTY_REF(TYPE, MemberName, PropertyName) \
    MakeEngineReference<TYPE, &TYPE::MemberName>(PropertyName, #TYPE, #MemberName)

// ==============================================================================
// Reflected functions
//
// RREFLECT_FUNCTION has two contexts, mirroring the two ways a type enters reflection.
//
// Inside an RCLASS body, after the member functions have been declared, it contributes
// a function to the class's own type metadata:
//
//     class APlayer : public RObject
//     {
//         RCLASS(APlayer)
//     public:
//         void ApplyDamage(float Amount);
//         float GetHealth() const;
//         RREFLECT_FUNCTION(ApplyDamage)
//         RREFLECT_FUNCTION(GetHealth)
//     };
//
// At namespace scope, it produces a descriptor for an ordinary type's registration:
//
//     RREFLECT_TYPE_WITH_MEMBERS(
//         FCalculator,
//         "Game_Telos",
//         ETypeKind::Struct,
//         RREFLECT_FUNCTION(FCalculator, Add)
//     );
//
// The in-class form appends to a per-class list populated during static initialization.
// The registrar runs later, when the module loads, so the list is complete by the time
// RegisterClass<TClass>() reads it.
//
// The whole surface, so a reader does not have to infer it from the definitions below:
//
//   Macro                          Context        Produces
//   RREFLECT_FUNCTION(Name)        in class       one class-list entry, display name = Name
//   RREFLECT_FUNCTION(T, Name)     namespace      one descriptor, display name = Name
//   RREFLECT_FUNCTION(T, N, D)     namespace      one descriptor, display name = D
//   RREFLECT_FUNCTION_NAMED(N, D)  in class       one class-list entry, display name = D
//   RREFLECT_FUNCTION_CLASS_PARAMETERS(N, D, ...)
//                                  in class       as NAMED, plus explicit parameter names
//   RREFLECT_FUNCTION_PARAMETERS(T, N, D, ...)
//                                  namespace      as the 3-argument form, plus parameter names
//   RREFLECT_FUNCTION_OVERLOAD(N, D, Signature)
//                                  in class       one class-list entry selected by Signature
//   RREFLECT_FUNCTION_OVERLOAD_OF(T, N, D, Signature)
//                                  namespace      one descriptor selected by Signature
//
// The split is by context, not by capability: in-class forms append to TClassReflection,
// namespace-scope forms return an FFunctionInfo the registration macro consumes. Both paths
// end in the same FFunctionInfo and the same registry validation.
// ==============================================================================

// Holds the functions an RCLASS class declared with the in-class RREFLECT_FUNCTION form.
// The list is per module, like the class's registrar: each DLL builds its own copy from
// the same header. RegisterClass<TClass>() copies it into the type descriptor; the type
// registry owns the copy from then on.
template <typename TClass>
struct TClassReflection
{
    static TArray<FPropertyInfo>& GetProperties()
    {
        static TArray<FPropertyInfo> Properties;
        return Properties;
    }

    static bool AddProperty(FPropertyInfo Property)
    {
        GetProperties().Add(std::move(Property));
        return true;
    }

    static FMetadata& GetMetadata()
    {
        static FMetadata Metadata;
        return Metadata;
    }

    static bool SetMetadata(FMetadata Metadata)
    {
        GetMetadata() = std::move(Metadata);
        return true;
    }

    static TArray<FFunctionInfo>& GetFunctions()
    {
        static TArray<FFunctionInfo> Functions;
        return Functions;
    }

    static bool AddFunction(FFunctionInfo Function)
    {
        GetFunctions().Add(std::move(Function));
        return true;
    }
};

// One argument form: in-class registration. ThisClass is installed by RCLASS.
#define RREFLECT_FUNCTION_1(FunctionName) \
    inline static const bool bReflectedFunction_##FunctionName = \
        TClassReflection<ThisClass>::AddFunction( \
            MakeOwnedFunction<ThisClass, &ThisClass::FunctionName>( \
                #FunctionName, \
                QualifiedTypeName<ThisClass>(), \
                #FunctionName))

// Two argument form: namespace-scope descriptor. TYPE is the reflected owner.
#define RREFLECT_FUNCTION_2(TYPE, FunctionName) \
    MakeFunction<TYPE, &TYPE::FunctionName>(#FunctionName, #TYPE, #FunctionName)

// Three argument form: namespace-scope descriptor with a display name.
#define RREFLECT_FUNCTION_3(TYPE, FunctionName, DisplayName) \
    MakeFunction<TYPE, &TYPE::FunctionName>(DisplayName, #TYPE, #FunctionName)

#define RREFLECT_FUNCTION_SELECT(_1, _2, _3, NAME, ...) NAME

// Dispatches on argument count. The one-argument form is only valid inside a class
// that already expanded RCLASS.
#define RREFLECT_FUNCTION(...) \
    RREFLECT_FUNCTION_SELECT(__VA_ARGS__, RREFLECT_FUNCTION_3, RREFLECT_FUNCTION_2, RREFLECT_FUNCTION_1)(__VA_ARGS__)

// In-class function with a display name that differs from the C++ identifier.
#define RREFLECT_FUNCTION_NAMED(FunctionName, DisplayName) \
    inline static const bool bReflectedFunction_##FunctionName = \
        TClassReflection<ThisClass>::AddFunction( \
            MakeOwnedFunction<ThisClass, &ThisClass::FunctionName>( \
                DisplayName, \
                QualifiedTypeName<ThisClass>(), \
                #FunctionName))

// In-class function with explicit parameter names. Pass one name per parameter.
#define RREFLECT_FUNCTION_CLASS_PARAMETERS(FunctionName, DisplayName, ...) \
    inline static const bool bReflectedFunction_##FunctionName = \
        TClassReflection<ThisClass>::AddFunction( \
            MakeOwnedFunction<ThisClass, &ThisClass::FunctionName>( \
                DisplayName, \
                QualifiedTypeName<ThisClass>(), \
                #FunctionName, \
                __VA_ARGS__))

// Namespace-scope descriptor with explicit parameter names.
#define RREFLECT_FUNCTION_PARAMETERS(TYPE, FunctionName, DisplayName, ...) \
    MakeFunction<TYPE, &TYPE::FunctionName>(DisplayName, #TYPE, #FunctionName, __VA_ARGS__)

#define TELOS_REFLECT_CONCAT_IMPL(A, B) A##B
#define TELOS_REFLECT_CONCAT(A, B) TELOS_REFLECT_CONCAT_IMPL(A, B)

// In-class registration of one overload. The one-argument form cannot name an overloaded
// function (the member pointer is ambiguous), so this form takes the exact signature and a
// display name that is unique within the class. The registry rejects two functions with the same
// reflected name, so each overload needs its own display name.
//
//     int Scale(int Value) const;
//     float Scale(float Value) const;
//     RREFLECT_FUNCTION_OVERLOAD(Scale, "ScaleInt",   int   (ThisClass::*)(int)   const);
//     RREFLECT_FUNCTION_OVERLOAD(Scale, "ScaleFloat", float (ThisClass::*)(float) const);
//
// The signature is the variadic tail so that commas inside it are safe. The variable name
// carries __COUNTER__ because two overloads share one C++ identifier. The signature tokens are
// recorded on the descriptor so code generation can select the same overload again.
#define RREFLECT_FUNCTION_OVERLOAD(FunctionName, DisplayName, ...) \
    inline static const bool TELOS_REFLECT_CONCAT(bReflectedOverload_##FunctionName##_, __COUNTER__) = \
        TClassReflection<ThisClass>::AddFunction( \
            MakeOwnedOverloadFunction<ThisClass, static_cast<__VA_ARGS__>(&ThisClass::FunctionName)>( \
                DisplayName, \
                QualifiedTypeName<ThisClass>(), \
                #FunctionName, \
                #__VA_ARGS__))

// Namespace-scope registration of one overload. Same contract as the in-class form, but it
// produces a descriptor for RREFLECT_TYPE_WITH_MEMBERS instead of appending to a class list.
#define RREFLECT_FUNCTION_OVERLOAD_OF(TYPE, FunctionName, DisplayName, ...) \
    MakeOverloadFunction<TYPE, static_cast<__VA_ARGS__>(&TYPE::FunctionName)>( \
        DisplayName, \
        #TYPE, \
        #FunctionName, \
        #__VA_ARGS__)

// Registers T as an ordinary value type with no properties.
#define RREFLECT_TYPE(T, ModuleName) \
    RegisterReflectedType<T>(FString(ModuleName), ETypeKind::Struct, #T)

// Registers T with an explicit kind. ETypeKind::Class is normally contributed by an RCLASS
// registrar; this macro is the direct path when a caller already has a type-level descriptor.
#define RREFLECT_TYPE_WITH_KIND(T, ModuleName, Kind) \
    RegisterReflectedType<T>(FString(ModuleName), Kind, #T)

// Registers T with a property list. Each RREFLECT_PROPERTY(...) becomes one FPropertyInfo.
// The registry resolves the member types of the properties once all registrations have
// arrived, so property order does not need to match the order members are declared in.
#define RREFLECT_TYPE_WITH_PROPERTIES(T, ModuleName, Kind, ...) \
    RegisterReflectedType<T>(FString(ModuleName), Kind, #T, __VA_ARGS__)

// Registers T with a mixed list of properties and functions. Each RREFLECT_PROPERTY(...)
// and each RREFLECT_FUNCTION(T, Name) becomes one descriptor; the registration helper
// separates them into the two arrays FTypeInfo stores.
#define RREFLECT_TYPE_WITH_MEMBERS(T, ModuleName, Kind, ...) \
    RegisterReflectedType<T>(FString(ModuleName), Kind, #T, __VA_ARGS__)

// Turns a reflected owner type and a pointer to one of its members into a property
// descriptor. The member pointer's declaring class may be a base of the owner; the
// compiler computes the derived-to-base adjustment, so inherited members keep working.
inline FPropertyInfo WithMetadata(FPropertyInfo Property, FMetadata Metadata)
{
    Property.Metadata = std::move(Metadata);
    return Property;
}

inline FFunctionInfo WithMetadata(FFunctionInfo Function, FMetadata Metadata)
{
    Function.Metadata = std::move(Metadata);
    return Function;
}

template <typename TOwner, auto MemberPointer>
FPropertyInfo MakeProperty(const char* PropertyName)
{
    using TProperty = TMemberProperty<TOwner, MemberPointer>;

    FPropertyInfo Property;
    Property.Name = PropertyName;
    Property.GetConst = &TProperty::GetConst;

    using TMemberType = std::remove_cv_t<typename TProperty::TMemberType>;
    if constexpr (PropertyAccessorDetail::TIsEngineObjectReference<TMemberType>::value)
    {
        // RPROPERTY handles engine-object pointers and handles automatically. The generated
        // HeaderTool descriptor need not guess pointer semantics from C++ spelling or require
        // a second annotation that can disagree with the actual member type.
        Property.Reference = EPropertyReference::EngineObject;
        Property.ResolveReference = &TProperty::ResolveReferenceValue;
        if constexpr (!TProperty::bIsReadOnly)
        {
            Property.GetMutable = &TProperty::GetMutable;
            if constexpr (std::is_copy_assignable_v<typename TProperty::TMemberType>)
                Property.CopyValue = &TProperty::CopyValue;
            Property.AssignReference = [](void* Instance, void* Object) -> bool
            {
                if (!Instance) return false;
                auto* Member = static_cast<TMemberType*>(TProperty::GetMutable(Instance));
                if (!Member) return false;
                PropertyAccessorDetail::TEngineReferencePointer<TMemberType>::FromObject(*Member, Object);
                return true;
            };
        }
        return Property;
    }

    Property.TypeName = TProperty::TypeName();
    using TValueType = typename TProperty::TValueType;
    using TArrayTraits = PropertyAccessorDetail::TArrayTraits<TValueType>;
    if constexpr (TArrayTraits::bIsArray)
    {
        using TElement = typename TArrayTraits::ElementType;
        // Engine-object pointers are reference elements, not reflected pointer values.
        // TArrayOperations installs the matching resolve/assign callbacks below.
        static_assert(!std::is_array_v<TElement> &&
                      (!std::is_pointer_v<TElement> ||
                       PropertyAccessorDetail::TIsEngineObjectReference<TElement>::value) &&
                      !std::is_reference_v<TElement> &&
                      !std::is_const_v<TElement> &&
                      !std::is_volatile_v<TElement>,
            "TArray elements must be reflected value types or engine-object references.");
        Property.Array = PropertyAccessorDetail::TArrayOperations<TElement>::Make();
    }

    using TMapTraits = PropertyAccessorDetail::TMapTraits<TValueType>;
    if constexpr (TMapTraits::bIsMap)
    {
        using TKey = typename TMapTraits::KeyType;
        using TValue = typename TMapTraits::ValueType;
        // Map keys remain ordinary hashable values. Mapped values may recursively
        // contain arrays and maps; their descriptors are generated by TMapOperations.
        static_assert(!PropertyAccessorDetail::TMapTraits<TKey>::bIsMap &&
                      !PropertyAccessorDetail::TArrayTraits<TKey>::bIsArray,
            "TMap keys must be ordinary value types.");
        static_assert(!std::is_pointer_v<TKey> && !std::is_reference_v<TKey> &&
                      !std::is_const_v<TKey> && !std::is_volatile_v<TKey> &&
                      (!std::is_pointer_v<TValue> ||
                       PropertyAccessorDetail::TIsEngineObjectReference<TValue>::value) &&
                      !std::is_reference_v<TValue> &&
                      !std::is_const_v<TValue> && !std::is_volatile_v<TValue>,
            "TMap keys must be ordinary value types; values must be ordinary values or engine-object references.");
        Property.Map = PropertyAccessorDetail::TMapOperations<TKey, TValue>::Make();
    }

    if constexpr (!TProperty::bIsReadOnly)
    {
        Property.GetMutable = &TProperty::GetMutable;
        if constexpr (std::is_copy_assignable_v<typename TProperty::TMemberType>)
            Property.CopyValue = &TProperty::CopyValue;
    }

    return Property;
}

// Token-carrying overload used by RREFLECT_PROPERTY. The tokens are the exact text the
// author wrote, so a generator can reproduce the declaration; they play no part in lookup
// or identity. Hand-built descriptors call the overload above and leave them empty.
template <typename TOwner, auto MemberPointer>
FPropertyInfo MakeProperty(const char* PropertyName, const char* SourceOwnerName, const char* SourceMemberName)
{
    FPropertyInfo Property = MakeProperty<TOwner, MemberPointer>(PropertyName);
    Property.SourceOwnerName = SourceOwnerName;
    Property.SourceMemberName = SourceMemberName;
    return Property;
}

// Turns a reflected owner type and a pointer-valued member into an engine-object reference
// property. The flag and the accessor are set together, so they cannot disagree; the
// registry validates the pair again for hand-built descriptors.
//
// The accessor reads the member's own storage. It does not reinterpret the member as an
// RObject* (a wrapper struct whose first member happens to be one would still be wrong):
// the reference follows the member type the compiler recorded.
//
// The property carries no TypeName: the declared member type is a pointer, and what the
// pointer refers to at run time is not the member's static type. The accessor is the
// authority, which is why the registry does not demand a type identity here.
template <typename TOwner, auto MemberPointer>
FPropertyInfo MakeEngineReference(const char* PropertyName)
{
    using TProperty = TMemberProperty<TOwner, MemberPointer>;
    using TMemberType = std::remove_cv_t<typename TProperty::TMemberType>;

    static_assert(PropertyAccessorDetail::TIsEngineObjectReference<TMemberType>::value,
        "An engine reference must be an RObject pointer, TStrongObjectPtr, or TWeakObjectPtr.");

    FPropertyInfo Property;
    Property.Name = PropertyName;
    Property.GetConst = &TProperty::GetConst;
    Property.Reference = EPropertyReference::EngineObject;
    Property.ResolveReference = &TProperty::ResolveReferenceValue;
    if constexpr (!TProperty::bIsReadOnly)
    {
        Property.GetMutable = &TProperty::GetMutable;
        if constexpr (std::is_copy_assignable_v<typename TProperty::TMemberType>)
            Property.CopyValue = &TProperty::CopyValue;
        Property.AssignReference = [](void* Instance, void* Object) -> bool
        {
            if (!Instance) return false;
            auto* Member = static_cast<TMemberType*>(TProperty::GetMutable(Instance));
            if (!Member) return false;
            PropertyAccessorDetail::TEngineReferencePointer<TMemberType>::FromObject(*Member, Object);
            return true;
        };
    }
    return Property;
}

// Token-carrying overload used by RREFLECT_PROPERTY_REF. Same contract as the MakeProperty
// token overload: the tokens feed the code generator and are not part of identity.
template <typename TOwner, auto MemberPointer>
FPropertyInfo MakeEngineReference(const char* PropertyName, const char* SourceOwnerName, const char* SourceMemberName)
{
    FPropertyInfo Property = MakeEngineReference<TOwner, MemberPointer>(PropertyName);
    Property.SourceOwnerName = SourceOwnerName;
    Property.SourceMemberName = SourceMemberName;
    return Property;
}

// ==============================================================================
// Member accumulation
//
// A registration site writes one flat list of RREFLECT_PROPERTY and RREFLECT_FUNCTION
// descriptors. The builder separates them by type, so the author does not have to
// maintain two parallel lists and the type descriptor keeps properties and functions
// in their own arrays.
// ==============================================================================

struct FReflectedTypeMembers
{
    TArray<FPropertyInfo> Properties;
    TArray<FFunctionInfo> Functions;
    TArray<FEnumValueInfo> EnumValues;
};

inline void AccumulateReflectedMember(FReflectedTypeMembers& Members, FEnumValueInfo Value)
{
    Members.EnumValues.Add(std::move(Value));
}

inline void AccumulateReflectedMember(FReflectedTypeMembers& Members, FPropertyInfo Property)
{
    Members.Properties.Add(std::move(Property));
}

inline void AccumulateReflectedMember(FReflectedTypeMembers& Members, TArray<FPropertyInfo> Properties)
{
    for (FPropertyInfo& Property : Properties)
        Members.Properties.Add(std::move(Property));
}

inline void AccumulateReflectedMember(FReflectedTypeMembers& Members, FFunctionInfo Function)
{
    Members.Functions.Add(std::move(Function));
}

// The RCLASS path supplies the per-class function list as one value rather than as a
// variadic expansion, because it is built at static initialization time.
inline void AccumulateReflectedMember(FReflectedTypeMembers& Members, TArray<FFunctionInfo> Functions)
{
    for (FFunctionInfo& Function : Functions)
    {
        Members.Functions.Add(std::move(Function));
    }
}

// Registers one reflected type: its compiler-derived name, kind, size, alignment and
// operations, plus the property and function list built by the caller. The registry
// validates the whole descriptor (including both member lists) before storing it; a
// descriptor that fails validation never reaches the table.
//
// A Class type gets no value operations on purpose. Its instances are objects with an
// owner and a registry-issued identity, so constructing one through FTypeOperations would
// bypass FObjectRegistry. The object runtime constructs through its factory instead.
//
// SourceTypeName is the exact type token written by the registration macro, kept for code
// generation. It is provenance, not identity: Name is what the registry looks types up by.
// An RCLASS registration passes null: the declaration the generator would have to re-emit
// is RCLASS, not a generic type-registration macro, and inventing one is worse than refusing.
template <typename T, typename... TMembers>
ETypeRegistrationResult RegisterReflectedTypeWithMetadata(
    const FString& ModuleName,
    ETypeKind Kind,
    const char* SourceTypeName,
    FMetadata Metadata,
    TMembers... Members)
{
    FReflectedTypeMembers Reflected;
    (AccumulateReflectedMember(Reflected, std::move(Members)), ...);

    FTypeInfo Info;
    Info.Name = QualifiedTypeName<T>();
    Info.SourceTypeName = SourceTypeName;
    Info.OwningModule = ModuleName;
    Info.PathModuleName = ReflectionRegistryDetail::GetCanonicalModulePathName(ModuleName);
    Info.Kind = Kind;
    Info.Metadata = std::move(Metadata);
    ReflectionRegistryDetail::PopulateEnumMetadata<T>(Info);
    Info.Size = sizeof(T);
    Info.Alignment = alignof(T);
    if (Kind != ETypeKind::Class)
    {
        Info.Operations = TTypeOperationsFor<T>::Make();
        TypeRegistrationDetail::SetCustomValueSerializer<T>(Info, Kind);
    }
    Info.Properties = std::move(Reflected.Properties);
    Info.Functions = std::move(Reflected.Functions);
    Info.EnumValues = std::move(Reflected.EnumValues);

    return FReflectionRegistry::Get().RegisterType(std::move(Info));
}

template <typename T, typename... TMembers>
ETypeRegistrationResult RegisterReflectedTypeWithSerializer(
    const FString& ModuleName,
    ETypeKind Kind,
    const char* SourceTypeName,
    bool (*Serializer)(FArchive&, void*),
    TMembers... Members)
{
    FReflectedTypeMembers Reflected;
    (AccumulateReflectedMember(Reflected, std::move(Members)), ...);

    FTypeInfo Info;
    Info.Name = QualifiedTypeName<T>();
    Info.SourceTypeName = SourceTypeName;
    Info.OwningModule = ModuleName;
    Info.PathModuleName = ReflectionRegistryDetail::GetCanonicalModulePathName(ModuleName);
    Info.Kind = Kind;
    ReflectionRegistryDetail::PopulateEnumMetadata<T>(Info);
    Info.Size = sizeof(T);
    Info.Alignment = alignof(T);
    if (Kind != ETypeKind::Class)
    {
        Info.Operations = TTypeOperationsFor<T>::Make();
        Info.SerializeCustom = Serializer;
    }
    Info.Properties = std::move(Reflected.Properties);
    Info.Functions = std::move(Reflected.Functions);
    Info.EnumValues = std::move(Reflected.EnumValues);
    return FReflectionRegistry::Get().RegisterType(std::move(Info));
}

template <typename T, typename... TMembers>
ETypeRegistrationResult RegisterReflectedType(
    const FString& ModuleName,
    ETypeKind Kind,
    const char* SourceTypeName,
    TMembers... Members)
{
    return RegisterReflectedTypeWithMetadata<T>(
        ModuleName, Kind, SourceTypeName, FMetadata{}, std::move(Members)...);
}
