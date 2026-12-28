#pragma once

#include "SerializationAPI.h"
#include "Archive.h"
#include "MemoryArchive.h"
#include "ReflectionRegistry.h"
#include <bit>
#include <concepts>
#include <cstdint>
#include <limits>
#include <type_traits>

// Integral values use little-endian byte order. Signed values preserve their bit pattern.
namespace SerializationDetail
{
    // std::in_range intentionally excludes wchar_t in some standard-library
    // implementations (including MSVC). Use the widest standard integer types
    // instead; intmax_t/uintmax_t can represent every standard integer type.
    template <typename TTo, typename TFrom>
    constexpr bool IsRepresentableAs(TFrom Value) noexcept
    {
        static_assert(std::is_integral_v<TTo> && std::is_integral_v<TFrom>);

        if constexpr (std::is_signed_v<TFrom>)
        {
            const std::intmax_t SignedValue = static_cast<std::intmax_t>(Value);
            if constexpr (std::is_signed_v<TTo>)
            {
                return SignedValue >= static_cast<std::intmax_t>(std::numeric_limits<TTo>::lowest()) &&
                       SignedValue <= static_cast<std::intmax_t>(std::numeric_limits<TTo>::max());
            }
            else
            {
                return SignedValue >= 0 &&
                       static_cast<std::uintmax_t>(SignedValue) <=
                           static_cast<std::uintmax_t>(std::numeric_limits<TTo>::max());
            }
        }
        else
        {
            const std::uintmax_t UnsignedValue = static_cast<std::uintmax_t>(Value);
            return UnsignedValue <= static_cast<std::uintmax_t>(std::numeric_limits<TTo>::max());
        }
    }

    template <typename T>
    bool SerializeIntegral(FArchive& Archive, T& Value);

    template <typename TWire, typename TValue>
    FArchive& SerializeFixedWidthIntegral(FArchive& Archive, TValue& Value)
    {
        TWire Encoded{};
        if (Archive.IsSaving())
        {
            if (!IsRepresentableAs<TWire>(Value))
            {
                Archive.SetError();
                return Archive;
            }
            Encoded = static_cast<TWire>(Value);
        }
        SerializeIntegral(Archive, Encoded);
        if (Archive.IsLoading() && !Archive.IsError())
        {
            if (!IsRepresentableAs<TValue>(Encoded))
                Archive.SetError();
            else
                Value = static_cast<TValue>(Encoded);
        }
        return Archive;
    }

    template <typename T>
    bool SerializeIntegral(FArchive& Archive, T& Value)
    {
        using Unsigned = std::make_unsigned_t<T>;
        Unsigned Bits = Archive.IsSaving() ? std::bit_cast<Unsigned>(Value) : Unsigned{0};
        uint8_t Encoded[sizeof(T)]{};

        if (Archive.IsSaving())
        {
            for (std::size_t Index = 0; Index < sizeof(T); ++Index)
            {
                Encoded[Index] = static_cast<uint8_t>((Bits >> (Index * 8)) & 0xFFu);
            }
        }

        Archive.SerializeBytes(Encoded, sizeof(T));
        if (Archive.IsLoading() && !Archive.IsError())
        {
            for (std::size_t Index = 0; Index < sizeof(T); ++Index)
            {
                Bits |= static_cast<Unsigned>(Encoded[Index]) << (Index * 8);
            }
            if constexpr (std::is_signed_v<T>)
                Value = std::bit_cast<T>(Bits);
            else
                Value = static_cast<T>(Bits);
        }
        return !Archive.IsError();
    }
}

template <typename T>
    requires (std::is_integral_v<T> && !std::is_same_v<T, bool>)
inline FArchive& operator<<(FArchive& Archive, T& Value)
{
    SerializationDetail::SerializeIntegral(Archive, Value);
    return Archive;
}

// Platform-sized integers have canonical wire widths: short=16, int=32,
// long/long long=64, wchar_t=32 bits (range-checked on load).
inline FArchive& operator<<(FArchive& A, short& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<int16_t>(A, V); }
inline FArchive& operator<<(FArchive& A, unsigned short& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<uint16_t>(A, V); }
inline FArchive& operator<<(FArchive& A, int& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<int32_t>(A, V); }
inline FArchive& operator<<(FArchive& A, unsigned int& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<uint32_t>(A, V); }
inline FArchive& operator<<(FArchive& A, long& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<int64_t>(A, V); }
inline FArchive& operator<<(FArchive& A, unsigned long& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<uint64_t>(A, V); }
inline FArchive& operator<<(FArchive& A, long long& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<int64_t>(A, V); }
inline FArchive& operator<<(FArchive& A, unsigned long long& V)
{ return SerializationDetail::SerializeFixedWidthIntegral<uint64_t>(A, V); }
inline FArchive& operator<<(FArchive& A, wchar_t& V)
{
    using TWire = std::conditional_t<std::is_signed_v<wchar_t>, int32_t, uint32_t>;
    return SerializationDetail::SerializeFixedWidthIntegral<TWire>(A, V);
}

inline FArchive& operator<<(FArchive& Archive, bool& Value)
{
    uint8_t Encoded = Archive.IsSaving() ? (Value ? 1u : 0u) : 0u;
    Archive.SerializeBytes(&Encoded, sizeof(Encoded));
    if (Archive.IsLoading() && !Archive.IsError())
    {
        if (Encoded > 1u) Archive.SetError();
        else Value = Encoded != 0;
    }
    return Archive;
}

template <typename T>
    requires std::is_enum_v<T>
inline FArchive& operator<<(FArchive& Archive, T& Value)
{
    using Underlying = std::underlying_type_t<T>;
    Underlying Encoded = static_cast<Underlying>(Value);
    Archive << Encoded;
    if (Archive.IsLoading() && !Archive.IsError()) Value = static_cast<T>(Encoded);
    return Archive;
}

template <typename T>
    requires (std::is_floating_point_v<T> && (sizeof(T) == sizeof(uint32_t) || sizeof(T) == sizeof(uint64_t)))
inline FArchive& operator<<(FArchive& Archive, T& Value)
{
    using BitsType = std::conditional_t<sizeof(T) == sizeof(uint32_t), uint32_t, uint64_t>;
    BitsType Bits = Archive.IsSaving() ? std::bit_cast<BitsType>(Value) : BitsType{0};
    Archive << Bits;
    if (Archive.IsLoading() && !Archive.IsError()) Value = std::bit_cast<T>(Bits);
    return Archive;
}

inline FArchive& operator<<(FArchive& Archive, FString& Value)
{
    Archive.SerializeString(Value);
    return Archive;
}

// Explicit custom serialization contract:
//     bool Serialize(FArchive& Archive);
// This is independent of reflection and does not imply RObject integration.
template <typename T>
    requires requires(T& Value, FArchive& Archive)
    {
        { Value.Serialize(Archive) } -> std::convertible_to<bool>;
    }
inline FArchive& operator<<(FArchive& Archive, T& Value)
{
    if (Archive.IsError())
        return Archive;
    if (!Value.Serialize(Archive)) Archive.SetError();
    return Archive;
}

// Returns whether a reflected property participates in the current archive purpose.
// Persistent archives omit Transient properties. Duplicate archives omit
// DuplicateTransient properties while retaining ordinary Transient properties.
Serialization_API bool ShouldSerializeReflectedProperty(
    const FArchive& Archive,
    const FPropertyInfo& Property);

// Serializes the declared properties of a reflected struct or class. Class values here
// are metadata views over an existing instance; object construction and object-reference
// identity remain the responsibility of the object runtime.
Serialization_API bool SerializeReflectedProperties(
    FArchive& Archive,
    void* Value,
    const FTypeInfoHandle& Type);

// Serializes an ordinary reflected struct by visiting its registered properties, or
// an enum using its registered C++ underlying integer type. TArray<T> and TMap<K, V>
// properties are encoded with a uint32 element count followed by their contents.
// TMap iteration order is unspecified, so its byte representation is not canonical.
// Duplicate keys in an input archive are rejected. MaxContainerElements bounds both
// containers during loading. ETypeKind::Class (engine-managed objects), engine-object
// references, unresolved properties, and unsupported primitive types fail. Failed
// container loads may leave a decoded prefix.
// Handle overload pins the declaring module for the complete serialization operation.
// Prefer this form whenever metadata comes from the live reflection registry.
Serialization_API bool SerializeReflected(FArchive& Archive, void* Value, const FTypeInfoHandle& Type);

template <typename T>
bool SerializeReflected(FArchive& Archive, T& Value)
{
    FTypeInfoHandle Type = FReflectionRegistry::Get().FindTypeHandle<T>();
    if (!Type)
    {
        Archive.SetError();
        return false;
    }
    return SerializeReflected(Archive, &Value, Type);
}
