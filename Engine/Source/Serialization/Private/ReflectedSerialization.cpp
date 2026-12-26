#include "Serialization.h"
#include "Templates/TypeName.h"

#include <cstring>
#include <limits>

namespace
{
    bool SerializeValue(FArchive& Archive, void* Value, const FTypeInfo& Type);
    bool SerializeReflectedValue(FArchive& Archive, void* Value, const FTypeInfo& Type);

    bool SerializePrimitive(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        if (!Value)
        {
            Archive.SetError();
            return false;
        }

#define SERIALIZE_REFLECTED_PRIMITIVE(ValueType) \
        if (Type.Name == QualifiedTypeName<ValueType>()) \
        { \
            Archive << *static_cast<ValueType*>(Value); \
            return !Archive.IsError(); \
        }

        SERIALIZE_REFLECTED_PRIMITIVE(bool)
        SERIALIZE_REFLECTED_PRIMITIVE(char)
        SERIALIZE_REFLECTED_PRIMITIVE(signed char)
        SERIALIZE_REFLECTED_PRIMITIVE(unsigned char)
        SERIALIZE_REFLECTED_PRIMITIVE(wchar_t)
        SERIALIZE_REFLECTED_PRIMITIVE(char8_t)
        SERIALIZE_REFLECTED_PRIMITIVE(char16_t)
        SERIALIZE_REFLECTED_PRIMITIVE(char32_t)
        SERIALIZE_REFLECTED_PRIMITIVE(short)
        SERIALIZE_REFLECTED_PRIMITIVE(unsigned short)
        SERIALIZE_REFLECTED_PRIMITIVE(int)
        SERIALIZE_REFLECTED_PRIMITIVE(unsigned int)
        SERIALIZE_REFLECTED_PRIMITIVE(long)
        SERIALIZE_REFLECTED_PRIMITIVE(unsigned long)
        SERIALIZE_REFLECTED_PRIMITIVE(long long)
        SERIALIZE_REFLECTED_PRIMITIVE(unsigned long long)
        SERIALIZE_REFLECTED_PRIMITIVE(int8_t)
        SERIALIZE_REFLECTED_PRIMITIVE(uint8_t)
        SERIALIZE_REFLECTED_PRIMITIVE(int16_t)
        SERIALIZE_REFLECTED_PRIMITIVE(uint16_t)
        SERIALIZE_REFLECTED_PRIMITIVE(int32_t)
        SERIALIZE_REFLECTED_PRIMITIVE(uint32_t)
        SERIALIZE_REFLECTED_PRIMITIVE(int64_t)
        SERIALIZE_REFLECTED_PRIMITIVE(uint64_t)
        SERIALIZE_REFLECTED_PRIMITIVE(float)
        SERIALIZE_REFLECTED_PRIMITIVE(double)

#undef SERIALIZE_REFLECTED_PRIMITIVE

        Archive.SetError();
        return false;
    }

    template <typename TUnderlying>
    bool SerializeEnumAs(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        static_assert(std::is_integral_v<TUnderlying> && !std::is_same_v<TUnderlying, bool>);

        if (!Value ||
            Type.EnumUnderlyingSize != sizeof(TUnderlying) ||
            Type.bEnumUnderlyingSigned != std::is_signed_v<TUnderlying>)
        {
            Archive.SetError();
            return false;
        }

        TUnderlying Encoded{};
        if (Archive.IsSaving())
            std::memcpy(&Encoded, Value, sizeof(TUnderlying));

        Archive << Encoded;

        if (Archive.IsLoading() && !Archive.IsError())
            std::memcpy(Value, &Encoded, sizeof(TUnderlying));

        return !Archive.IsError();
    }

    bool SerializeEnum(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        if (!Value || Type.Kind != ETypeKind::Enum || !Type.EnumUnderlyingTypeName)
        {
            Archive.SetError();
            return false;
        }

#define SERIALIZE_ENUM_UNDERLYING(UnderlyingType) \
        if (Type.EnumUnderlyingTypeName == QualifiedTypeName<UnderlyingType>()) \
            return SerializeEnumAs<UnderlyingType>(Archive, Value, Type);

        SERIALIZE_ENUM_UNDERLYING(char)
        SERIALIZE_ENUM_UNDERLYING(signed char)
        SERIALIZE_ENUM_UNDERLYING(unsigned char)
        SERIALIZE_ENUM_UNDERLYING(wchar_t)
        SERIALIZE_ENUM_UNDERLYING(char8_t)
        SERIALIZE_ENUM_UNDERLYING(char16_t)
        SERIALIZE_ENUM_UNDERLYING(char32_t)
        SERIALIZE_ENUM_UNDERLYING(short)
        SERIALIZE_ENUM_UNDERLYING(unsigned short)
        SERIALIZE_ENUM_UNDERLYING(int)
        SERIALIZE_ENUM_UNDERLYING(unsigned int)
        SERIALIZE_ENUM_UNDERLYING(long)
        SERIALIZE_ENUM_UNDERLYING(unsigned long)
        SERIALIZE_ENUM_UNDERLYING(long long)
        SERIALIZE_ENUM_UNDERLYING(unsigned long long)

#undef SERIALIZE_ENUM_UNDERLYING

        Archive.SetError();
        return false;
    }

    bool IsSupportedPrimitiveType(const FTypeInfo& Type)
    {
        return Type.Name == QualifiedTypeName<bool>() ||
            Type.Name == QualifiedTypeName<char>() ||
            Type.Name == QualifiedTypeName<signed char>() ||
            Type.Name == QualifiedTypeName<unsigned char>() ||
            Type.Name == QualifiedTypeName<wchar_t>() ||
            Type.Name == QualifiedTypeName<char8_t>() ||
            Type.Name == QualifiedTypeName<char16_t>() ||
            Type.Name == QualifiedTypeName<char32_t>() ||
            Type.Name == QualifiedTypeName<short>() ||
            Type.Name == QualifiedTypeName<unsigned short>() ||
            Type.Name == QualifiedTypeName<int>() ||
            Type.Name == QualifiedTypeName<unsigned int>() ||
            Type.Name == QualifiedTypeName<long>() ||
            Type.Name == QualifiedTypeName<unsigned long>() ||
            Type.Name == QualifiedTypeName<long long>() ||
            Type.Name == QualifiedTypeName<unsigned long long>() ||
            Type.Name == QualifiedTypeName<int8_t>() ||
            Type.Name == QualifiedTypeName<uint8_t>() ||
            Type.Name == QualifiedTypeName<int16_t>() ||
            Type.Name == QualifiedTypeName<uint16_t>() ||
            Type.Name == QualifiedTypeName<int32_t>() ||
            Type.Name == QualifiedTypeName<uint32_t>() ||
            Type.Name == QualifiedTypeName<int64_t>() ||
            Type.Name == QualifiedTypeName<uint64_t>() ||
            Type.Name == QualifiedTypeName<float>() ||
            Type.Name == QualifiedTypeName<double>();
    }

    bool SerializeReference(FArchive& Archive, void*& Reference)
    {
        // Reflection only identifies a reference slot and exposes its type-erased
        // accessors. The archive consumer owns its identity and wire-format policy.
        return Archive.SerializeReference(Reference);
    }

    bool SerializeArray(FArchive& Archive, void* Value, const FArrayPropertyInfo& Array)
    {
        if (!Value || !Array.IsArray() ||
            (!Array.bElementsAreReferences && (!Array.ElementType ||
             Array.ElementType->Kind == ETypeKind::Class ||
             (Array.ElementType->Kind == ETypeKind::Primitive && !IsSupportedPrimitiveType(*Array.ElementType)))))
        {
            Archive.SetError();
            return false;
        }

        // Registration records save and load capabilities separately. A save-only array
        // (for example, an element type that cannot be default-constructed) must not be
        // asked to decode into an empty destination.
        if ((Archive.IsSaving() && (!Array.Num || !Array.GetConst)) ||
            (Archive.IsLoading() && !Array.CanLoad()))
        {
            Archive.SetError();
            return false;
        }

        uint32_t Count = 0;
        if (Archive.IsSaving())
        {
            const int32_t Num = Array.Num(Value);
            if (Num < 0 || static_cast<uint64_t>(Num) > Archive.GetMaxContainerElements())
            {
                Archive.SetError();
                return false;
            }
            Count = static_cast<uint32_t>(Num);
        }

        Archive << Count;
        if (Archive.IsError())
            return false;

        if (Archive.IsLoading())
        {
            if (static_cast<uint64_t>(Count) > Archive.GetMaxContainerElements() ||
                Count > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
                !Array.AddDefault)
            {
                Archive.SetError();
                return false;
            }

            // A load replaces the destination array. If a later element fails, the archive
            // reports failure and the array may contain the successfully decoded prefix.
            Array.Clear(Value);
            for (uint32_t Index = 0; Index < Count; ++Index)
            {
                void* Element = Array.AddDefault(Value);
                if (!Element)
                {
                    Archive.SetError();
                    return false;
                }
                if (Array.bElementsAreReferences)
                {
                    void* Object = nullptr;
                    if (!SerializeReference(Archive, Object) ||
                        !Array.AssignReference || !Array.AssignReference(Element, Object))
                    {
                        Archive.SetError();
                        return false;
                    }
                }
                else if (!SerializeValue(Archive, Element, *Array.ElementType))
                {
                    Archive.SetError();
                    return false;
                }
            }
            return !Archive.IsError();
        }

        for (uint32_t Index = 0; Index < Count; ++Index)
        {
            const void* Element = Array.GetConst(Value, static_cast<int32_t>(Index));
            if (!Element)
            {
                Archive.SetError();
                return false;
            }
            if (Array.bElementsAreReferences)
            {
                if (!Array.ResolveReference)
                {
                    Archive.SetError();
                    return false;
                }
                void* Object = Array.ResolveReference(Element);
                if (!SerializeReference(Archive, Object))
                    return false;
            }
            else if (!SerializeValue(Archive, const_cast<void*>(Element), *Array.ElementType))
            {
                Archive.SetError();
                return false;
            }
        }
        return !Archive.IsError();
    }

    bool IsSupportedMapValueType(const FTypeInfo& Type)
    {
        if (Type.Kind == ETypeKind::Class)
            return false;
        if (Type.Kind == ETypeKind::Primitive)
            return IsSupportedPrimitiveType(Type);
        if (Type.Kind == ETypeKind::Enum)
            return Type.EnumUnderlyingTypeName != nullptr;
        return Type.Kind == ETypeKind::Struct;
    }

    struct FMapSaveContext
    {
        FArchive* Archive;
        const FTypeInfo* KeyType;
        const FTypeInfo* ValueType;
        bool bValuesAreReferences = false;
        void* (*MapResolveValueReference)(const void*) = nullptr;
        uint32_t SerializedCount = 0;
    };

    void SerializeMapEntry(const void* Key, const void* Value, void* RawContext)
    {
        auto& Context = *static_cast<FMapSaveContext*>(RawContext);
        if (Context.Archive->IsError())
            return;
        if (!Key || !Value ||
            !SerializeValue(*Context.Archive, const_cast<void*>(Key), *Context.KeyType))
        {
            Context.Archive->SetError();
            return;
        }
        if (Context.bValuesAreReferences)
        {
            if (!Context.MapResolveValueReference)
            {
                Context.Archive->SetError();
                return;
            }
            void* Object = Context.MapResolveValueReference(Value);
            if (!SerializeReference(*Context.Archive, Object))
                return;
        }
        else if (!SerializeValue(*Context.Archive, const_cast<void*>(Value), *Context.ValueType))
        {
            Context.Archive->SetError();
            return;
        }
        ++Context.SerializedCount;
    }

    bool SerializeMap(FArchive& Archive, void* Value, const FMapPropertyInfo& Map)
    {
        if (!Value || !Map.IsMap() || !Map.KeyType ||
            (!Map.bValuesAreReferences && (!Map.ValueType || !IsSupportedMapValueType(*Map.ValueType))) ||
            !IsSupportedMapValueType(*Map.KeyType) || Map.bKeysAreReferences)
        {
            Archive.SetError();
            return false;
        }

        // As with arrays, the metadata declares enumeration and mutation capabilities
        // separately; a map that can be written cannot necessarily be reconstructed.
        if ((Archive.IsSaving() && (!Map.Num || !Map.ForEach || !Map.KeyType ||
                (!Map.bValuesAreReferences && !Map.ValueType))) ||
            (Archive.IsLoading() && !Map.CanLoad()))
        {
            Archive.SetError();
            return false;
        }

        uint32_t Count = 0;
        if (Archive.IsSaving())
        {
            const int32_t Num = Map.Num(Value);
            if (Num < 0 || static_cast<uint64_t>(Num) > Archive.GetMaxContainerElements())
            {
                Archive.SetError();
                return false;
            }
            Count = static_cast<uint32_t>(Num);
        }

        Archive << Count;
        if (Archive.IsError())
            return false;

        if (Archive.IsSaving())
        {
            FMapSaveContext Context{ &Archive, Map.KeyType, Map.ValueType, Map.bValuesAreReferences, Map.ResolveValueReference, 0 };
            Map.ForEach(Value, &SerializeMapEntry, &Context);
            if (!Archive.IsError() && Context.SerializedCount != Count)
                Archive.SetError();
            return !Archive.IsError();
        }

        if (static_cast<uint64_t>(Count) > Archive.GetMaxContainerElements() ||
            Count > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
        {
            Archive.SetError();
            return false;
        }

        // The destination is replaced only after the count has passed its safety bound.
        Map.Clear(Value);
        for (uint32_t Index = 0; Index < Count; ++Index)
        {
            void* Key = Map.CreateKey();
            if (!Key)
            {
                Archive.SetError();
                return false;
            }

            const bool bKeyDecoded = SerializeValue(Archive, Key, *Map.KeyType);
            if (!bKeyDecoded)
            {
                Map.DestroyKey(Key);
                return false;
            }

            if (Map.Contains(Value, Key))
            {
                // Duplicate serialized keys are malformed; silently overwriting would
                // make the decoded result depend on the order of the archive entries.
                Map.DestroyKey(Key);
                Archive.SetError();
                return false;
            }

            void* MappedValue = Map.FindOrAdd(Value, Key);
            Map.DestroyKey(Key);
            if (!MappedValue)
            {
                Archive.SetError();
                return false;
            }
            if (Map.bValuesAreReferences)
            {
                void* Object = nullptr;
                if (!SerializeReference(Archive, Object) ||
                    !Map.AssignValueReference || !Map.AssignValueReference(MappedValue, Object))
                {
                    Archive.SetError();
                    return false;
                }
            }
            else if (!SerializeValue(Archive, MappedValue, *Map.ValueType))
            {
                Archive.SetError();
                return false;
            }
        }

        return !Archive.IsError();
    }

    bool SerializeProperties(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        if (!Value ||
            (Type.Kind != ETypeKind::Struct && Type.Kind != ETypeKind::Class))
        {
            Archive.SetError();
            return false;
        }

        // FString is a reflected struct with a deliberately opaque implementation.
        if (Type.Kind == ETypeKind::Struct &&
            Type.Name == QualifiedTypeName<FString>())
        {
            Archive << *static_cast<FString*>(Value);
            return !Archive.IsError();
        }

        for (const FPropertyInfo& Property : Type.Properties)
        {
            if (Archive.IsError())
                return false;

            if (!ShouldSerializeReflectedProperty(Archive, Property))
                continue;

            if (!Property.GetConst)
            {
                Archive.SetError();
                return false;
            }
            if (Property.Reference != EPropertyReference::None)
            {
                if (Archive.IsSaving())
                {
                    if (!Property.ResolveReference)
                    {
                        Archive.SetError();
                        return false;
                    }
                    void* Object = Property.ResolveReference(Value);
                    if (!SerializeReference(Archive, Object))
                        return false;
                }
                else
                {
                    if (!Property.GetMutable || !Property.AssignReference)
                    {
                        Archive.SetError();
                        return false;
                    }
                    void* Object = nullptr;
                    if (!SerializeReference(Archive, Object) ||
                        !Property.AssignReference(Value, Object))
                    {
                        Archive.SetError();
                        return false;
                    }
                }
                continue;
            }

            void* MemberValue = nullptr;
            if (Archive.IsSaving())
                MemberValue = const_cast<void*>(Property.GetConst(Value));
            else
            {
                if (!Property.GetMutable)
                {
                    Archive.SetError();
                    return false;
                }
                MemberValue = Property.GetMutable(Value);
            }

            if (!MemberValue)
            {
                Archive.SetError();
                return false;
            }

            if (Property.Array.IsArray())
            {
                if (!SerializeArray(Archive, MemberValue, Property.Array))
                    return false;
                continue;
            }
            if (Property.Map.IsMap())
            {
                if (!SerializeMap(Archive, MemberValue, Property.Map))
                    return false;
                continue;
            }

            if (!Property.Type || !SerializeValue(Archive, MemberValue, *Property.Type))
                return false;
        }

        return !Archive.IsError();
    }

    bool SerializeStruct(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        if (Type.Kind != ETypeKind::Struct)
        {
            Archive.SetError();
            return false;
        }
        return SerializeProperties(Archive, Value, Type);
    }

    bool SerializeValue(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        if (!Value || Archive.IsError())
        {
            Archive.SetError();
            return false;
        }

        switch (Type.Kind)
        {
            case ETypeKind::Primitive:
                return SerializePrimitive(Archive, Value, Type);
            case ETypeKind::Enum:
                return SerializeEnum(Archive, Value, Type);
            case ETypeKind::Struct:
                return SerializeStruct(Archive, Value, Type);
            case ETypeKind::Class:
            default:
                Archive.SetError();
                return false;
        }
    }
}

bool ShouldSerializeReflectedProperty(
    const FArchive& Archive,
    const FPropertyInfo& Property)
{
    switch (Archive.GetPurpose())
    {
    case EArchivePurpose::Persistent:
        return !Property.Metadata.Has("Transient");
    case EArchivePurpose::Duplicate:
        return !Property.Metadata.Has("DuplicateTransient");
    default:
        return false;
    }
}

bool SerializeReflectedProperties(
    FArchive& Archive,
    void* Value,
    const FTypeInfoHandle& Type)
{
    if (!Type ||
        (Type->Kind != ETypeKind::Class && Type->Kind != ETypeKind::Struct))
    {
        Archive.SetError();
        return false;
    }

    // The handle pins the module for all property accessors and nested type operations.
    try
    {
        return SerializeProperties(Archive, Value, *Type);
    }
    catch (...)
    {
        Archive.SetError();
        return false;
    }
}

bool SerializeReflected(FArchive& Archive, void* Value, const FTypeInfoHandle& Type)
{
    if (!Type)
    {
        Archive.SetError();
        return false;
    }

    // Keep the handle alive until all property callbacks and nested type operations finish.
    return SerializeReflectedValue(Archive, Value, *Type);
}

namespace
{
bool SerializeReflectedValue(FArchive& Archive, void* Value, const FTypeInfo& Type)
{
    if (Archive.IsError() || !Value)
    {
        Archive.SetError();
        return false;
    }

    if (Type.Kind != ETypeKind::Struct && Type.Kind != ETypeKind::Enum)
    {
        Archive.SetError();
        return false;
    }

    // Container callbacks and reflected constructors may allocate or throw. Treat
    // those failures like malformed input instead of unwinding through archive callers.
    try
    {
        return SerializeValue(Archive, Value, Type);
    }
    catch (...)
    {
        Archive.SetError();
        return false;
    }
}
}
