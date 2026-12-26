#pragma once
#include "Containers/String.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Metadata.h"
#include "Templates/TypeName.h"
#include <type_traits>

struct FTypeInfo;
struct FPropertyValueInfo;

// Type-erased operations for a reflected TArray<T> value. ElementValueInfo describes
// the slot recursively (ordinary value, engine-object reference, array, or map). The
// callbacks and child descriptor are instantiated in the module that owns the property.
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
    FPropertyValueInfo* ElementValueInfo = nullptr;

    bool IsArray() const { return ElementTypeName != nullptr || ElementValueInfo != nullptr; }
    bool CanSave() const;
    bool CanLoad() const;
};


// Type-erased operations for a reflected TMap<TKey, TValue> value. KeyValueInfo and
// MappedValueInfo describe their values recursively; keys are constrained to ordinary
// hashable values by the registration helpers.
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
    FPropertyValueInfo* KeyValueInfo = nullptr;
    FPropertyValueInfo* MappedValueInfo = nullptr;

    bool IsMap() const { return KeyTypeName != nullptr || ValueTypeName != nullptr; }
    bool CanSave() const;
    bool CanVisit() const;
    bool CanLoad() const;
};

enum class EPropertyValueKind : uint8_t
{
    Value,
    EngineObjectReference,
    Array,
    Map
};

// This descriptor graph is module-owned template-static metadata. Its callbacks and
// resolved type pointers are consumed only while the owning reflected type's module lease
// is alive; the registry's module dependency graph includes every resolved leaf type.
struct FPropertyValueInfo
{
    EPropertyValueKind Kind = EPropertyValueKind::Value;
    const char* TypeName = nullptr;
    const FTypeInfo* Type = nullptr;
    void* (*ResolveReference)(const void*) = nullptr;
    bool (*AssignReference)(void*, void*) = nullptr;
    FArrayPropertyInfo Array;
    FMapPropertyInfo Map;

    bool CanSave() const
    {
        switch (Kind)
        {
        case EPropertyValueKind::EngineObjectReference: return ResolveReference != nullptr;
        case EPropertyValueKind::Array: return Array.CanSave();
        case EPropertyValueKind::Map: return Map.CanSave();
        case EPropertyValueKind::Value: return Type != nullptr;
        default: return false;
        }
    }
    bool CanLoad() const
    {
        switch (Kind)
        {
        case EPropertyValueKind::EngineObjectReference: return AssignReference != nullptr;
        case EPropertyValueKind::Array: return Array.CanLoad();
        case EPropertyValueKind::Map: return Map.CanLoad();
        case EPropertyValueKind::Value: return Type != nullptr;
        default: return false;
        }
    }
    bool CanVisit() const
    {
        switch (Kind)
        {
        case EPropertyValueKind::EngineObjectReference: return ResolveReference != nullptr;
        case EPropertyValueKind::Array: return Array.IsArray() && Array.ElementValueInfo && Array.ElementValueInfo->CanVisit();
        case EPropertyValueKind::Map: return Map.CanVisit();
        case EPropertyValueKind::Value: return Type != nullptr;
        default: return false;
        }
    }
};

inline bool FArrayPropertyInfo::CanSave() const
{
    return IsArray() && Num && GetConst &&
           (!ElementValueInfo || ElementValueInfo->CanSave());
}

inline bool FArrayPropertyInfo::CanLoad() const
{
    return IsArray() && Clear && AddDefault &&
           (ElementValueInfo ? ElementValueInfo->CanLoad() : (ElementType || bElementsAreReferences));
}

inline bool FMapPropertyInfo::CanSave() const
{
    return IsMap() && KeyType && !bKeysAreReferences && Num && ForEach &&
           (!KeyValueInfo || KeyValueInfo->CanSave()) &&
           (MappedValueInfo ? MappedValueInfo->CanSave() : (ValueType || bValuesAreReferences));
}

inline bool FMapPropertyInfo::CanVisit() const
{
    return IsMap() && Num && ForEach &&
           (KeyValueInfo ? KeyValueInfo->CanVisit() : (KeyType || bKeysAreReferences)) &&
           (MappedValueInfo ? MappedValueInfo->CanVisit() : (ValueType || bValuesAreReferences));
}

inline bool FMapPropertyInfo::CanLoad() const
{
    return IsMap() && KeyType && !bKeysAreReferences && Clear && Contains &&
           FindOrAdd && CreateKey && DestroyKey && bCanCreateKey && bCanDefaultConstructValue &&
           (MappedValueInfo ? MappedValueInfo->CanLoad() : (ValueType || bValuesAreReferences));
}

namespace PropertyAccessorDetail
{
    template <typename TPointer, typename = void>
    struct TIsEngineObjectReference : std::false_type {};
    template <typename TPointer, typename = void>
    struct TEngineReferencePointer;
    template <typename T> struct TPropertyValueOperations;

    template <typename T> struct TMapTraits { static constexpr bool bIsMap = false; };
    template <typename K, typename V> struct TMapTraits<TMap<K, V>>
    {
        static constexpr bool bIsMap = true;
        using KeyType = K;
        using ValueType = V;
    };

    template <typename T> struct TArrayTraits { static constexpr bool bIsArray = false; };
    template <typename T> struct TArrayTraits<TArray<T>>
    {
        static constexpr bool bIsArray = true;
        using ElementType = T;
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
            static_assert(!std::is_pointer_v<K> && !std::is_reference_v<K> &&
                          !std::is_const_v<K> && !std::is_volatile_v<K> &&
                          !TMapTraits<K>::bIsMap && !TArrayTraits<K>::bIsArray,
                "TMap keys must be ordinary value types.");
            static_assert(!std::is_reference_v<V> && !std::is_const_v<V> &&
                          !std::is_volatile_v<V> &&
                          (!std::is_pointer_v<V> || TIsEngineObjectReference<V>::value),
                "TMap values must be ordinary values, nested containers, or engine-object references.");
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
            Info.KeyValueInfo = &TPropertyValueOperations<K>::Get();
            Info.MappedValueInfo = &TPropertyValueOperations<V>::Get();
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
            }
            return Info;
        }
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
            static_assert(!std::is_array_v<T> && !std::is_reference_v<T> &&
                          !std::is_const_v<T> && !std::is_volatile_v<T> &&
                          (!std::is_pointer_v<T> || TIsEngineObjectReference<T>::value),
                "TArray elements must be reflected value types, nested containers, or engine-object references.");
            FArrayPropertyInfo Info;
            Info.ElementTypeName = QualifiedTypeName<T>();
            Info.Num = &Num;
            Info.GetConst = &GetConst;
            Info.GetMutable = &GetMutable;
            Info.Clear = &Clear;
            Info.ElementValueInfo = &TPropertyValueOperations<T>::Get();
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
            }
            if constexpr (std::is_default_constructible_v<T>)
                Info.AddDefault = &AddDefault;
            return Info;
        }
    };

    template <typename T>
    struct TPropertyValueOperations
    {
        static FPropertyValueInfo& Get()
        {
            static FPropertyValueInfo Info = Make();
            return Info;
        }

        static FPropertyValueInfo Make()
        {
            FPropertyValueInfo Info;
            if constexpr (TIsEngineObjectReference<T>::value)
            {
                Info.Kind = EPropertyValueKind::EngineObjectReference;
                Info.TypeName = QualifiedTypeName<T>();
                Info.ResolveReference = [](const void* Value) -> void*
                {
                    return Value ? TEngineReferencePointer<T>::ToObject(*static_cast<const T*>(Value)) : nullptr;
                };
                Info.AssignReference = [](void* Value, void* Object) -> bool
                {
                    if (!Value) return false;
                    TEngineReferencePointer<T>::FromObject(*static_cast<T*>(Value), Object);
                    return true;
                };
            }
            else if constexpr (TArrayTraits<T>::bIsArray)
            {
                using TElement = typename TArrayTraits<T>::ElementType;
                Info.Kind = EPropertyValueKind::Array;
                Info.Array = TArrayOperations<TElement>::Make();
            }
            else if constexpr (TMapTraits<T>::bIsMap)
            {
                using TKey = typename TMapTraits<T>::KeyType;
                using TValue = typename TMapTraits<T>::ValueType;
                Info.Kind = EPropertyValueKind::Map;
                Info.Map = TMapOperations<TKey, TValue>::Make();
            }
            else
            {
                Info.Kind = EPropertyValueKind::Value;
                Info.TypeName = QualifiedTypeName<T>();
            }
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

    // Copies this property from one complete owner instance to another. Null for
    // read-only or non-copy-assignable members.
    bool (*CopyValue)(void* DestinationInstance, const void* SourceInstance) = nullptr;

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

    template <typename TPointer, typename>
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

    static bool CopyValue(void* DestinationInstance, const void* SourceInstance)
        requires (!std::is_const_v<TMemberType> && std::is_copy_assignable_v<TMemberType>)
    {
        TOwner* Destination = static_cast<TOwner*>(DestinationInstance);
        const TOwner* Source = static_cast<const TOwner*>(SourceInstance);
        (static_cast<TDeclaringClass*>(Destination)->*MemberPointer) =
            (static_cast<const TDeclaringClass*>(Source)->*MemberPointer);
        return true;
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
};