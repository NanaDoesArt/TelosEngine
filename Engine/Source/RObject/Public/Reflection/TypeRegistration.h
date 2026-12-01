#pragma once
#include "RObjectAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Reflection/PropertyInfo.h"
#include "Reflection/TypeInfo.h"
#include "Reflection/ReflectionRegistry.h"
#include "Templates/TypeName.h"
#include <initializer_list>
#include <utility>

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
#define RREFLECT_PROPERTY(TYPE, MemberName, PropertyName) \
    MakeProperty<TYPE, &TYPE::MemberName>(PropertyName, #TYPE, #MemberName)

// One reflected property that names another live engine object. The member must be a
// non-const pointer (RObject* or a pointer to a subclass). Marking it explicitly is what
// lets visitation follow it: ETypeKind::Class on the member type is not a reference signal.
#define RREFLECT_PROPERTY_REF(TYPE, MemberName, PropertyName) \
    MakeEngineReference<TYPE, &TYPE::MemberName>(PropertyName, #TYPE, #MemberName)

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

// Turns a reflected owner type and a pointer to one of its members into a property
// descriptor. The member pointer's declaring class may be a base of the owner; the
// compiler computes the derived-to-base adjustment, so inherited members keep working.
template <typename TOwner, auto MemberPointer>
FPropertyInfo MakeProperty(const char* PropertyName)
{
    using TProperty = TMemberProperty<TOwner, MemberPointer>;

    FPropertyInfo Property;
    Property.Name = PropertyName;
    Property.TypeName = TProperty::TypeName();
    Property.GetConst = &TProperty::GetConst;

    if constexpr (!TProperty::bIsReadOnly)
    {
        Property.GetMutable = &TProperty::GetMutable;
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

    static_assert(std::is_pointer_v<TMemberType>,
        "An engine reference property must be a pointer member; this one holds its value.");
    static_assert(!std::is_const_v<std::remove_pointer_t<TMemberType>>,
        "An engine reference must point at a mutable object: visitation hands out RObject*.");

    FPropertyInfo Property;
    Property.Name = PropertyName;
    Property.GetConst = &TProperty::GetConst;
    Property.Reference = EPropertyReference::EngineObject;
    Property.ResolveReference = &TProperty::ResolveReferenceValue;
    if constexpr (!TProperty::bIsReadOnly)
    {
        Property.GetMutable = &TProperty::GetMutable;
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


// Registers one reflected type: its compiler-derived name, kind, size, alignment and
// operations, plus a property list built by the caller. The registry validates the whole
// descriptor (including the property list) before storing it; a descriptor that fails
// validation never reaches the table.
//
// A Class type gets no value operations on purpose. Its instances are objects with an
// owner and a registry-issued identity, so constructing one through FTypeOperations would
// bypass FObjectRegistry. The object runtime constructs through its factory instead.
//
// SourceTypeName is the exact type token written by the registration macro, kept for code
// generation. It is provenance, not identity: Name is what the registry looks types up by.
// An RCLASS registration passes null: the declaration the generator would have to re-emit
// is RCLASS, not a generic type-registration macro, and inventing one is worse than refusing.
template <typename T, typename... TProperties>
ETypeRegistrationResult RegisterReflectedType(const FString& ModuleName, ETypeKind Kind, const char* SourceTypeName, TProperties... Properties)
{
    FTypeInfo Info;
    Info.Name = QualifiedTypeName<T>();
    Info.SourceTypeName = SourceTypeName;
    Info.OwningModule = ModuleName;
    Info.Kind = Kind;
    Info.Size = sizeof(T);
    Info.Alignment = alignof(T);
    if (Kind != ETypeKind::Class)
    {
        Info.Operations = TTypeOperationsFor<T>::Make();
    }
    Info.Properties = TArray<FPropertyInfo>(std::initializer_list<FPropertyInfo>{ Properties... });

    return FReflectionRegistry::Get().RegisterType(std::move(Info));
}