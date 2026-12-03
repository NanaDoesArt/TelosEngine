#pragma once
#include "ReflectionAPI.h"
#include "Containers/String.h"
#include "TypeInfo.h"
#include "Templates/TypeName.h"
#include <cstdint>
#include <type_traits>
#include <utility>

// Result of a type registration.
//
// Registered and AlreadyRegistered are both success. A type declared in a header is
// compiled into every module that includes it, so the same descriptor legitimately
// arrives more than once; the extra copies are accepted and ignored. Only the first
// registration owns the metadata and its function pointers.
//
// Failed means two different views of one type name disagree: a different kind, a
// different layout, or a different property list. That is an ODR-level mistake and
// must be reported instead of silently keeping one module's definition for both.
enum class ETypeRegistrationResult : uint8_t
{
    Registered,
    AlreadyRegistered,
    Failed
};

namespace ReflectionRegistryDetail
{
    // Only ordinary object types are values the registry can describe. Arrays need an
    // element/count descriptor that does not exist yet, and TTypeOperationsFor cannot
    // copy or compare an array without decaying it to a pointer. A member of array type
    // may still appear in a property list; its Type stays unresolved until array support
    // arrives, which is visible through CountUnresolvedProperties().
    template <typename T>
    constexpr void ValidateValueType()
    {
        static_assert(!std::is_void_v<T>, "A reflected value type cannot be void.");
        static_assert(!std::is_reference_v<T>, "Register the referred-to type, not a reference.");
        static_assert(!std::is_const_v<T> && !std::is_volatile_v<T>,
            "Register the unqualified value type, not a cv-qualified one.");
        static_assert(!std::is_function_v<T>, "A reflected value type cannot be a function type.");
        static_assert(!std::is_array_v<T>,
            "Array types are not reflected yet. Reflect the element type; an array member "
            "keeps its TypeName and stays unresolved until array support exists.");
        static_assert(!std::is_union_v<T>, "Union reflection is not supported yet.");
        static_assert(std::is_object_v<T>, "A reflected value type must be an object type.");
    }

    template <typename T>
    void PopulateEnumMetadata(FTypeInfo& Info)
    {
        if constexpr (std::is_enum_v<T>)
        {
            using TUnderlying = std::underlying_type_t<T>;
            static_assert(std::is_integral_v<TUnderlying> && !std::is_same_v<TUnderlying, bool>,
                "A reflected enum must use an integral underlying type.");
            static_assert(sizeof(TUnderlying) == 1 || sizeof(TUnderlying) == 2 ||
                          sizeof(TUnderlying) == 4 || sizeof(TUnderlying) == 8,
                "Reflected enum underlying types must be 1, 2, 4, or 8 bytes.");
            Info.EnumUnderlyingTypeName = QualifiedTypeName<TUnderlying>();
            Info.EnumUnderlyingSize = sizeof(TUnderlying);
            Info.bEnumUnderlyingSigned = std::is_signed_v<TUnderlying>;
        }
    }
}

// ==============================================================================
// Reflection registry
//
// The one owner and lookup point for FTypeInfo metadata. It registers types, resolves
// member-type identities, handles duplicate registrations, records which module owns
// each type, and removes metadata before its owning library is freed.
//
// It does not create or destroy values, construct CDOs, or own objects. Those remain
// the object runtime's responsibilities.
//
// Threading: registration and lookup happen on the game thread during module load,
// module teardown, and engine startup. The registry is not internally synchronized.
//
// Lifetime: FindType() returns a pointer into registry-owned storage. The pointer is
// valid until that type is unregistered. A type cannot be unregistered while another
// registered type has a property that names it, so a property's Type pointer does not
// dangle when its module unloads first. Consumers that cache a pointer across a module
// unload must re-query it afterwards.
// ==============================================================================

class Reflection_API FReflectionRegistry
{
public:
    static FReflectionRegistry& Get();

    // Low-level registration. The caller has already described the type, including its
    // property list. The registry validates the descriptor, takes ownership of its
    // strings and property array, registers the type shell immediately (so later types
    // can refer to it), and resolves any properties whose member types are now known.
    //
    // Taking FTypeInfo by value lets a builder hand over a finished descriptor without
    // a second copy; the registry moves it into its table.
    ETypeRegistrationResult RegisterType(FTypeInfo Info);

    // Describes T from its compiler facts and registers it with no properties. Suitable
    // for built-in values and for types whose members are registered separately. A type
    // with reflected members uses the property builder instead, which fills Properties
    // before calling RegisterType(FTypeInfo).
    //
    // ETypeKind::Class deliberately gets no value operations: its instances are engine
    // objects, constructed through FObjectRegistry's factory, never through metadata.
    template <typename T>
    ETypeRegistrationResult RegisterType(const FString& ModuleName, ETypeKind Kind)
    {
        ReflectionRegistryDetail::ValidateValueType<T>();

        FTypeInfo Info;
        Info.Name = QualifiedTypeName<T>();
        Info.OwningModule = ModuleName;
        Info.Kind = Kind;
        ReflectionRegistryDetail::PopulateEnumMetadata<T>(Info);
        Info.Size = sizeof(T);
        Info.Alignment = alignof(T);
        if (Kind != ETypeKind::Class)
        {
            Info.Operations = TTypeOperationsFor<T>::Make();
        }
        return RegisterType(std::move(Info));
    }

    // Null when the name is not registered. Name is matched exactly; the registry keys
    // types by the compiler-qualified name interned in Core.
    const FTypeInfo* FindType(const char* Name) const;
    const FTypeInfo* FindType(const FString& Name) const;

    // Finds a registered type by its canonical path, e.g. /Script/Game.Characters.Player.
    const FTypeInfo* FindTypeByPath(const char* Path) const;
    const FTypeInfo* FindTypeByPath(const FString& Path) const;

    // cv-qualifiers and references are stripped: 'const int' names the same reflected
    // value type as 'int'.
    template <typename T>
    const FTypeInfo* FindType() const
    {
        return FindType(QualifiedTypeName<std::remove_cvref_t<T>>());
    }

    // Removes a type only when ModuleName owns it. Another module's copy of the same
    // descriptor is a no-op and returns true.
    //
    // Returns false, leaving everything untouched, while any other registered type has
    // a property whose TypeName is this type. That includes a type owned by the same
    // module: the module's unregistration pass retries after the referring type is gone.
    // This is what keeps a property's Type pointer from dangling.
    bool UnregisterType(const char* Name, const FString& ModuleName);
    bool UnregisterType(const FString& Name, const FString& ModuleName);

    template <typename T>
    bool UnregisterType(const FString& ModuleName)
    {
        return UnregisterType(QualifiedTypeName<std::remove_cvref_t<T>>(), ModuleName);
    }

    // Removes every type owned by ModuleName, or nothing at all: a module leaves as a unit.
    //
    // Returns false, leaving the registry untouched, when any type the module owns is still
    // named by a property of a type that stays registered. References between the module's
    // own types do not block it: they are leaving together.
    //
    // Teardown order depends on this being atomic: a caller that also has other state to
    // release (the object runtime's lifetime scope) must ask CanUnregisterModuleTypes()
    // first, so a refused unload does not destroy half of the module.
    bool UnregisterModuleTypes(const FString& ModuleName);
    
    // True when UnregisterModuleTypes(ModuleName) would remove every type the module owns
    // and return true. Never mutates anything. Logs each type that has to stay, once.
    bool CanUnregisterModuleTypes(const FString& ModuleName) const;


    // Fills FPropertyInfo::Type and function ReturnType/parameter Type for every
    // reference whose TypeName is now registered. Called after each registration; also
    // public so a caller can retry explicitly and inspect what remains.
    void ResolveTypeReferences();

    // Kept as the name existing callers use. Resolves both properties and functions.
    void ResolveProperties() { ResolveTypeReferences(); }


    // Number of registered properties whose Type is still null because their member type
    // has not been registered. Engine types have none; a nonzero count after a module's
    // registrations usually means a member type was never registered, or is an array (which
    // is not supported yet). Engine references are not counted: they have no declared member
    // type to resolve, so a null Type is their normal state.
    int32_t CountUnresolvedProperties() const;
    
    // Number of function return types and parameter types still waiting for their value
    // type to be registered. A void return and a void pointee have no type to resolve and
    // are not counted.
    int32_t CountUnresolvedFunctionTypes() const;

    int32_t GetRegisteredTypeCount() const;
};