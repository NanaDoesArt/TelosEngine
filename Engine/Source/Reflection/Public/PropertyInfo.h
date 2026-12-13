#pragma once
#include "Containers/String.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Metadata.h"
#include "Templates/TypeName.h"
#include <type_traits>

struct FTypeInfo;

// Type-erased operations for a reflected TArray<T> property. The callbacks are instantiated
// in the module that owns the containing reflected type and are removed with that metadata.
struct FArrayPropertyInfo
{
    const char* ElementTypeName = nullptr;
    const FTypeInfo* ElementType = nullptr;
    int32_t (*Num)(const void*) = nullptr;
    const void* (*GetConst)(const void*, int32_t) = nullptr;
    void* (*GetMutable)(void*, int32_t) = nullptr;
    void (*Clear)(void*) = nullptr;
    void* (*AddDefault)(void*) = nullptr;
    bool bElementsAreReferences = false;
    void* (*ResolveReference)(const void*) = nullptr;
    bool (*AssignReference)(void*, void*) = nullptr;
    FString (*GetPersistentID)(const void*) = nullptr;

    bool IsArray() const { return ElementTypeName != nullptr; }

    // Saving only needs to read the existing elements. Loading additionally replaces the
    // destination, which requires an element type that can be default-constructed in place.
    // Keeping the two capabilities separate lets the serializer reject a save-only array
    // during a load instead of discovering the missing operation at run time.
    bool CanSave() const { return IsArray() && Num && GetConst; }
    bool CanLoad() const { return IsArray() && (ElementType || bElementsAreReferences) && Clear && AddDefault; }
};


// Type-erased operations for a reflected TMap<TKey, TValue> property.
struct FMapPropertyInfo
{
    const char* KeyTypeName = nullptr;
    const char* ValueTypeName = nullptr;
    const FTypeInfo* KeyType = nullptr;
    const FTypeInfo* ValueType = nullptr;

    using FEntryVisitor = void (*)(const void*, const void*, void*);
    int32_t (*Num)(const void*) = nullptr;
    void (*ForEach)(const void*, FEntryVisitor, void*) = nullptr;
    void (*Clear)(void*) = nullptr;
    bool (*Contains)(const void*, const void*) = nullptr;
    void* (*FindOrAdd)(void*, const void*) = nullptr;
    void* (*CreateKey)() = nullptr;
    void (*DestroyKey)(void*) = nullptr;
    bool bCanCreateKey = false;
    bool bCanDefaultConstructValue = false;
    bool bKeysAreReferences = false;
    void* (*ResolveKeyReference)(const void*) = nullptr;
    bool bValuesAreReferences = false;
    void* (*ResolveValueReference)(const void*) = nullptr;
    bool (*AssignValueReference)(void*, void*) = nullptr;
    FString (*GetValuePersistentID)(const void*) = nullptr;

    bool IsMap() const { return KeyTypeName != nullptr || ValueTypeName != nullptr; }

    // Same split as arrays: a map can always be enumerated for saving, but loading also
    // needs to clear, create keys, and insert them.
    bool CanSave() const { return IsMap() && KeyType && (ValueType || bValuesAreReferences) && !bKeysAreReferences && Num && ForEach; }
    bool CanVisit() const
    {
        return IsMap() && (KeyType || bKeysAreReferences) &&
               (ValueType || bValuesAreReferences) && Num && ForEach;
    }
    bool CanLoad() const
    {
        return IsMap() && KeyType && Clear && Contains &&
               FindOrAdd && CreateKey && DestroyKey &&
               bCanCreateKey && bCanDefaultConstructValue && (ValueType || bValuesAreReferences) && !bKeysAreReferences;
    }
};

namespace PropertyAccessorDetail
{
    template <typename TPointer, typename = void>
    struct TIsEngineObjectReference;
    template <typename TPointer, typename = void>
    struct TEngineReferencePointer;

    template <typename T> struct TMapTraits { static constexpr bool bIsMap = false; };
    template <typename K, typename V> struct TMapTraits<TMap<K, V>>
    {
        static constexpr bool bIsMap = true;
        using KeyType = K;
        using ValueType = V;
    };

    template <typename K, typename V>
    struct TMapOperations
    {
        static int32_t Num(const void* Value)
        {
            return static_cast<const TMap<K, V>*>(Value)->Num();
        }
        static void ForEach(const void* Value, FMapPropertyInfo::FEntryVisitor Visitor, void* Context)
        {
            if (!Visitor) return;
            for (const auto& Pair : *static_cast<const TMap<K, V>*>(Value))
                Visitor(&Pair.first, &Pair.second, Context);
        }
        static void Clear(void* Value)
        {
            static_cast<TMap<K, V>*>(Value)->Empty();
        }
        static bool Contains(const void* Value, const void* Key)
        {
            return Value && Key && static_cast<const TMap<K, V>*>(Value)->Contains(*static_cast<const K*>(Key));
        }
        static void* FindOrAdd(void* Value, const void* Key)
        {
            if constexpr (std::is_default_constructible_v<V>)
            {
                return Value && Key
                    ? &static_cast<TMap<K, V>*>(Value)->FindOrAdd(*static_cast<const K*>(Key))
                    : nullptr;
            }
            return nullptr;
        }
        static void* CreateKey()
        {
            if constexpr (std::is_default_constructible_v<K>) return new K();
            return nullptr;
        }
        static void DestroyKey(void* Key)
        {
            delete static_cast<K*>(Key);
        }
        static FMapPropertyInfo Make()
        {
            FMapPropertyInfo Info;
            Info.KeyTypeName = QualifiedTypeName<K>();
            Info.ValueTypeName = QualifiedTypeName<V>();
            Info.Num = &Num;
            Info.ForEach = &ForEach;
            Info.Clear = &Clear;
            Info.Contains = &Contains;
            Info.FindOrAdd = &FindOrAdd;
            Info.CreateKey = &CreateKey;
            Info.DestroyKey = &DestroyKey;
            Info.bCanCreateKey = std::is_default_constructible_v<K>;
            Info.bCanDefaultConstructValue = std::is_default_constructible_v<V>;
            if constexpr (TIsEngineObjectReference<K>::value)
            {
                Info.bKeysAreReferences = true;
                Info.ResolveKeyReference = [](const void* Key) -> void*
                {
                    return Key ? TEngineReferencePointer<K>::ToObject(*static_cast<const K*>(Key)) : nullptr;
                };
            }
            if constexpr (TIsEngineObjectReference<V>::value)
            {
                Info.bValuesAreReferences = true;
                Info.ResolveValueReference = [](const void* Value) -> void*
                {
                    return Value ? TEngineReferencePointer<V>::ToObject(*static_cast<const V*>(Value)) : nullptr;
                };
                Info.AssignValueReference = [](void* Value, void* Object) -> bool
                {
                    if (!Value) return false;
                    TEngineReferencePointer<V>::FromObject(*static_cast<V*>(Value), Object);
                    return true;
                };
                Info.GetValuePersistentID = [](const void* Value) -> FString
                {
                    return Value ? TEngineReferencePointer<V>::GetPersistentID(*static_cast<const V*>(Value)) : FString();
                };
            }
            return Info;
        }
    };

    template <typename T> struct TArrayTraits { static constexpr bool bIsArray = false; };
    template <typename T> struct TArrayTraits<TArray<T>>
    {
        static constexpr bool bIsArray = true;
        using ElementType = T;
    };

    template <typename T>
    struct TArrayOperations
    {
        static int32_t Num(const void* Value)
        {
            return static_cast<const TArray<T>*>(Value)->Num();
        }
        static const void* GetConst(const void* Value, int32_t Index)
        {
            const TArray<T>& Array = *static_cast<const TArray<T>*>(Value);
            return Array.IsValidIndex(Index) ? &Array[Index] : nullptr;
        }
        static void* GetMutable(void* Value, int32_t Index)
        {
            TArray<T>& Array = *static_cast<TArray<T>*>(Value);
            return Array.IsValidIndex(Index) ? &Array[Index] : nullptr;
        }
        static void Clear(void* Value)
        {
            static_cast<TArray<T>*>(Value)->Empty();
        }
        static void* AddDefault(void* Value)
        {
            if constexpr (std::is_default_constructible_v<T>)
                return &static_cast<TArray<T>*>(Value)->Emplace();
            else
                return nullptr;
        }
        static FArrayPropertyInfo Make()
        {
            FArrayPropertyInfo Info;
            Info.ElementTypeName = QualifiedTypeName<T>();
            Info.Num = &Num;
            Info.GetConst = &GetConst;
            Info.GetMutable = &GetMutable;
            Info.Clear = &Clear;
            if constexpr (TIsEngineObjectReference<T>::value)
            {
                Info.bElementsAreReferences = true;
                Info.ResolveReference = [](const void* Element) -> void*
                {
                    return Element ? TEngineReferencePointer<T>::ToObject(*static_cast<const T*>(Element)) : nullptr;
                };
                Info.AssignReference = [](void* Element, void* Object) -> bool
                {
                    if (!Element) return false;
                    TEngineReferencePointer<T>::FromObject(*static_cast<T*>(Element), Object);
                    return true;
                };
                Info.GetPersistentID = [](const void* Element) -> FString
                {
                    return Element ? TEngineReferencePointer<T>::GetPersistentID(*static_cast<const T*>(Element)) : FString();
                };
            }
            if constexpr (std::is_default_constructible_v<T>)
                Info.AddDefault = &AddDefault;
            return Info;
        }
    };
}

// References between values
//
// A property either holds its value (the common case) or names another live object. The
// distinction is metadata, not a guess from the member type: ETypeKind::Class describes a
// type that has object-runtime semantics, which says nothing about whether a *property*
// of that type is a reference. A member of an engine-object type can be held by value, and
// a pointer to one can be stored in a plain struct.
//
// A reference property carries its own accessor, ResolveReference, which reads the member
// through its real type at its real offset. Nothing may assume the pointer is the first
// bytes of the member's storage.
// ==============================================================================
enum class EPropertyReference : uint8_t
{
    None,
    EngineObject
};

// ==============================================================================
// Reflected properties
//
// A property is one member of a reflected type: a name, the type of the member,
// and a pair of accessors that turn an instance pointer into the member's address.
//
// Accessors are functions, not stored offsets. An offset would only be correct for
// standard-layout types and would silently break on a class with virtual bases or
// an inherited member that sits at a non-zero offset. The member pointer is the
// source of truth: the compiler computes the adjustment once, in the module that
// knows the complete class definition.
//
// GetMutable is null for a const member. That is the whole read-only signal; no
// separate flag can disagree with the accessor that actually exists. GetConst is
// always present.
//
// Type is filled in by the reflection registry. It points at the metadata for the
// member's value type (cv-qualifiers removed), which may be another struct, a
// primitive, or a pointer.
//
// Lifetime: Name is owned by the registry, not by the module that declared the
// property. The accessors point into the module that instantiated the template;
// the registry removes the property before that module's library is freed.
// ==============================================================================

struct FPropertyInfo
{
    FString Name;

    // Generic declaration metadata. Its keys have no built-in meaning in Reflection.
    FMetadata Metadata;

    // The exact tokens written in the registration macro, kept so a generator can re-emit
    // the declaration:
    //
    //     RREFLECT_PROPERTY(FPlayerData, Health, "Health")
    //     -> SourceOwnerName "FPlayerData", SourceMemberName "Health"
    //
    // Provenance only. Identity comes from Name and TypeName; the registry never reads
    // these. Empty for a descriptor built by hand; ReflectionCodegen refuses to emit
    // source for a property whose tokens are missing rather than inventing a C++ name.
    FString SourceOwnerName;
    FString SourceMemberName;

    // Interned identity of the member's value type, produced by TMemberProperty::TypeName().
    // The registry resolves Type from this after every registration for the module has
    // arrived, so the order in which two types are registered does not matter. Null for an
    // engine reference (whose referent type is dynamic) and for a hand-built descriptor that
    // supplies Type directly.
    const char* TypeName = nullptr;

    // Resolved metadata for TypeName. Null while the member type is not registered yet, and
    // always null for an engine reference: what a reference points at is a runtime property
    // of the value, not something the member's declared type can name.
    const FTypeInfo* Type = nullptr;

    // Instance -> mutable member address. Null when the member is const.
    void* (*GetMutable)(void* Instance) = nullptr;

    // Instance -> member address. Always present.
    const void* (*GetConst)(const void* Instance) = nullptr;
    
    // Present for TArray<T> members. TypeName still identifies the declared container;
    // ElementTypeName/ElementType identify the value stored in each slot.
    FArrayPropertyInfo Array;

    // Present for TMap<TKey, TValue> members.
    FMapPropertyInfo Map;

    // What the member's value names, if anything. None for an ordinary value member.
    EPropertyReference Reference = EPropertyReference::None;

    // Instance -> the referenced object, or null when the member is null. Present exactly
    // when Reference != None; the registry refuses a descriptor where the two disagree, so
    // a consumer can trust the flag and never has to inspect the member type to find out
    // whether a pointer is an engine reference. The result is an opaque object pointer.
    // ReflectionVisitation reports it as void*; the object runtime's typed wrapper in
    // Object/ObjectVisitation.h is what gives EngineObject its RObject* meaning.
    void* (*ResolveReference)(const void* Instance) = nullptr;
    bool (*AssignReference)(void* Instance, void* Object) = nullptr;
    FString (*GetReferencePersistentID)(const void* Instance) = nullptr;

    bool IsReadOnly() const
    {
        return GetMutable == nullptr;
    }
};

namespace PropertyAccessorDetail
{
    // Turns 'TMember TDeclaringClass::*' into its two types. A pointer to a member
    // inherited from a base keeps the base as TDeclaringClass, which is exactly what
    // the accessor needs to perform the derived-to-base adjustment.
    template <typename T>
    struct TMemberPointerTraits;

    template <typename TDeclaringClass, typename TMember>
    struct TMemberPointerTraits<TMember TDeclaringClass::*>
    {
        using TDeclaringClassType = TDeclaringClass;
        using TMemberType = TMember;
    };

    // Turns a value stored in an engine-reference member into the object runtime's canonical
    // handle. The generic reflection layer cannot name RObject; RObject's public headers
    // specialize this hook for raw pointers and strong/weak object handles.
    // The generic reflection layer cannot decide what an engine object is. RObject
    // specializes this trait for pointers to RObject-derived classes; keeping the
    // default false makes accidental references to arbitrary C++ pointers a compile error.
    template <typename TPointer, typename = void>
    struct TIsEngineObjectReference : std::false_type {};

    template <typename TPointer, typename = void>
    struct TEngineReferencePointer
    {
        static void* ToObject(TPointer Pointer)
        {
            return const_cast<void*>(static_cast<const void*>(Pointer));
        }
    };
}

// ==============================================================================
// One property binding: a reflected owner type and a pointer to one of its members.
//
//     TMemberProperty<FTransformData, &FTransformData::Location>
//
// TOwner is the type being registered, not the type that declared the member. Both
// are needed: for '&FDerived::InheritedMember' the member pointer's class is the
// base, and the accessor must first convert the owner pointer to that base so the
// compiler applies the correct offset. Casting the void* straight to the base would
// only work when the base happens to sit at offset zero.
//
// TMemberProperty is a compile-time descriptor. It stores nothing; every accessor
// is a static function and TypeName() is a call into Core's interned name table.
// ==============================================================================
template <typename TOwner, auto MemberPointer>
struct TMemberProperty
{
    static_assert(!std::is_const_v<TOwner> && !std::is_volatile_v<TOwner> && !std::is_reference_v<TOwner>,
        "The reflected owner must be an unqualified class type, not a reference.");

    static_assert(std::is_class_v<TOwner>,
        "The reflected owner must be a class or struct.");

    static_assert(std::is_member_object_pointer_v<decltype(MemberPointer)>,
        "A reflected property must point to a non-static data member.");

    using TTraits = PropertyAccessorDetail::TMemberPointerTraits<decltype(MemberPointer)>;
    using TDeclaringClass = typename TTraits::TDeclaringClassType;
    using TMemberType = typename TTraits::TMemberType;

    // The member type as the registry sees it. A 'const int' member is a property of
    // type 'int' that happens to be read-only, not a distinct type.
    using TValueType = std::remove_cv_t<TMemberType>;

    static_assert(std::is_base_of_v<TDeclaringClass, TOwner>,
        "The member's class must be the reflected owner or one of its bases.");

    static_assert(std::is_convertible_v<TOwner*, TDeclaringClass*>,
        "The member's class must be a public, unambiguous base of the reflected owner.");

    static_assert(!std::is_volatile_v<TMemberType>,
        "Volatile properties are not supported: a void* accessor cannot preserve volatile semantics.");

    inline static constexpr bool bIsReadOnly = std::is_const_v<TMemberType>;

    // Interned in Core; identical for every module that reflects this member type.
    static const char* TypeName()
    {
        return QualifiedTypeName<TValueType>();
    }

    static void* GetMutable(void* Instance)
        requires (!std::is_const_v<TMemberType>)
    {
        TOwner* Owner = static_cast<TOwner*>(Instance);
        return &(static_cast<TDeclaringClass*>(Owner)->*MemberPointer);
    }

    static const void* GetConst(const void* Instance)
    {
        const TOwner* Owner = static_cast<const TOwner*>(Instance);
        return &(static_cast<const TDeclaringClass*>(Owner)->*MemberPointer);
    }
    
    // Instance -> the pointer held by the member, or null. Only instantiated for properties
    // marked EPropertyReference::EngineObject; reads the member through its real type, so
    // the pointer does not have to sit at any particular offset inside the member. The
    // result is the object runtime's canonical handle, not the member's raw address: the
    // TEngineReferencePointer hook adjusts a pointer-to-derived to the RObject subobject.
    static void* ResolveReferenceValue(const void* Instance)
    {
        return PropertyAccessorDetail::TEngineReferencePointer<TMemberType>::ToObject(
            *static_cast<TMemberType const*>(GetConst(Instance)));
    }
    static FString GetReferencePersistentIDValue(const void* Instance)
    {
        return PropertyAccessorDetail::TEngineReferencePointer<TMemberType>::GetPersistentID(
            *static_cast<TMemberType const*>(GetConst(Instance)));
    }
};