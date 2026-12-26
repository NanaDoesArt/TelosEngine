#pragma once
#include "Containers/Array.h"
#include "Containers/String.h"
#include "PropertyInfo.h"
#include "Metadata.h"
#include "TypeOperations.h"
#include <cstddef>
#include <cstdint>

class FArchive;

#include "FunctionInfo.h"

// ==============================================================================
// Reflected type kinds
//
// Primitive covers every value that has no reflected structure of its own:
// arithmetic types, enums that are described only as values, and pointers. A
// pointer is deliberately not a distinct kind yet: whether it owns something is a
// property of the member, not of the pointer type, and reference tracking is not
// part of this layer.
//
// Struct is an ordinary C++ class or struct value type. Class is a type that also
// has object-runtime semantics: an RObject subclass whose RCLASS registrar contributed
// it here. C++ itself cannot tell 'class' from 'struct', so the kind is chosen by the
// registration, not guessed from the type. A Class describes engine-managed objects,
// which is why object registration leaves Operations empty: only FObjectRegistry's
// factory may construct one, never the generic value operations.
//
// Enum exists from the first stage so an enum can be described by its underlying
// value type without pretending to be a struct with no properties. Enum value
// lists and bit flags are a later consumer.
// ==============================================================================

enum class ETypeKind : uint8_t
{
    Primitive,
    Enum,
    Struct,
    Class
};

// ==============================================================================
// Reflected type metadata
//
// The central description of one C++ type. It says what the type is, how large it
// is, and what operations its values support. RObject is not mentioned anywhere:
// an ordinary struct gets an FTypeInfo and never participates in object ownership.
//
// Operations are stored by value, not by pointer. The registry owns FTypeInfo
// objects, so a pointer would either point back into module static storage (which
// dies first) or require a second engine-owned table whose address must stay
// stable. Four function pointers are cheap to copy, and a by-value member cannot
// dangle. The pointers themselves still belong to the module that instantiated
// TTypeOperationsFor; the registry removes the type before that library is freed.
//
// Name, Path, PackagePath, OwningModule and PathModuleName are FString copies
// owned by the registry. OwningModule is the internal loader/lifetime identity;
// PackagePath is the virtual namespace contributed by the module. PathModuleName is used
// only for the default /Script/<module> namespace when no package was contributed.
// Path is assigned from PackagePath (or that fallback) and the C++ type name.
//
// Properties are in declaration order as the registration supplied them. They are
// not sorted: an inspector or serializer that wants a stable order can sort names,
// while a human-authored list stays readable in the order it was written.
// ==============================================================================

// One named enumerator. ValueBits preserves the exact underlying bit pattern,
// including unsigned 64-bit values. Aliases remain separate named entries.
struct FEnumValueInfo
{
    FString Name;
    uint64_t ValueBits = 0;
    int64_t SignedValue = 0;
    bool bIsSigned = false;
    FMetadata Metadata;

    int64_t GetSignedValue() const { return SignedValue; }
    uint64_t GetUnsignedValue() const { return ValueBits; }
};

struct FTypeInfo
{
    // Compiler-qualified C++ type name. This remains the registry's internal key.
    FString Name;

    // Canonical engine-facing identity: /Script/<CanonicalModule>.<Namespace>.<Type>.
    // Reserved characters in the module segment are percent-encoded (e.g. '.' -> '%2E').
    // Source-file location is deliberately excluded. Renaming the type/namespace or
    // moving it to another module changes the path; moving its source file does not.
    FString Path;

    // Virtual package identity used in canonical reflected paths. This is
    // independent of the module that owns the implementation and metadata.
    // Example: /Engine/RObject for a class implemented by Engine_RObject.
    FString PackagePath;

    // Internal module identity used by the loader and lifetime system.
    FString OwningModule;

    // Module segment used by the default /Script namespace. This is distinct from
    // OwningModule, which remains the loader and lifetime identity.
    FString PathModuleName;

    // The C++ token written at the registration site ("FPlayerData", "RegistryTest::FOuter"),
    // captured by the registration macros so a generator can re-emit the declaration.
    // Provenance only: identity is Name, which is interned from the compiler's view of the
    // type. Empty for a descriptor built by hand; ReflectionCodegen refuses to emit source
    // rather than invent a token.
    FString SourceTypeName;

    ETypeKind Kind = ETypeKind::Primitive;

    // Exact C++ underlying integer type for ETypeKind::Enum. The name is interned in
    // Core and remains valid across module boundaries. Non-enums leave these fields empty.
    const char* EnumUnderlyingTypeName = nullptr;
    std::size_t EnumUnderlyingSize = 0;
    bool bEnumUnderlyingSigned = false;

    std::size_t Size = 0;
    std::size_t Alignment = 0;

    FTypeOperations Operations;

    // Optional value serializer for opaque reflected structs. ETypeKind::Class uses
    // the virtual RObject::Serialize path instead.
    bool (*SerializeCustom)(FArchive&, void*) = nullptr;

    // Declaration metadata supplied by the author. Reflection stores and exposes it;
    // consumers such as Config and Serialization define what individual keys mean.
    FMetadata Metadata;

    // Declaration-order enumerators; duplicate values are valid aliases.
    TArray<FEnumValueInfo> EnumValues;

    TArray<FPropertyInfo> Properties;
    TArray<FFunctionInfo> Functions;

    const FEnumValueInfo* FindEnumValue(const char* EnumeratorName) const
    {
        if (!EnumeratorName || Kind != ETypeKind::Enum) return nullptr;
        for (const FEnumValueInfo& Value : EnumValues)
            if (Value.Name == EnumeratorName) return &Value;
        return nullptr;
    }

    // Returns null when the property does not exist. The pointer is valid until the
    // type's metadata is removed or replaced by a new registration; registered
    // metadata is immutable while it is live.
    const FPropertyInfo* FindProperty(const char* PropertyName) const
    {
        if (!PropertyName)
        {
            return nullptr;
        }

        for (const FPropertyInfo& Property : Properties)
        {
            if (Property.Name == PropertyName)
            {
                return &Property;
            }
        }

        return nullptr;
    }
    // Returns null when the function does not exist. Only the functions this type
    // declared are stored here; an RObject class finds inherited functions by walking
    // FClassInfo's super-class chain, not by copying them into every subclass.
    const FFunctionInfo* FindFunction(const char* FunctionName) const
    {
        if (!FunctionName)
        {
            return nullptr;
        }

        for (const FFunctionInfo& Function : Functions)
        {
            if (Function.Name == FunctionName)
            {
                return &Function;
            }
        }

        return nullptr;
    }
};
