#include "Serialization.h"
#include "MemoryArchive.h"
#include "Templates/TypeName.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <vector>

namespace
{
    constexpr uint32_t MaxReflectedValueDepth = 256;
    bool SerializeValue(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth = 0);
    bool SerializeReflectedValue(FArchive& Archive, void* Value, const FTypeInfo& Type);
    bool SerializePropertyValue(FArchive& Archive, void* Value, const FPropertyValueInfo& Info, uint32_t Depth = 0);
    bool SerializeArray(FArchive& Archive, void* Value, const FArrayPropertyInfo& Array, uint32_t Depth = 0);
    bool SerializeMap(FArchive& Archive, void* Value, const FMapPropertyInfo& Map, uint32_t Depth = 0);
    bool SerializeProperties(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth = 0);
    bool SerializeStruct(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth = 0);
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


    bool IsSupportedReflectedValueType(const FTypeInfo& Type)
    {
        if (Type.Kind == ETypeKind::Class)
            return false;
        if (Type.Kind == ETypeKind::Primitive)
            return IsSupportedPrimitiveType(Type);
        if (Type.Kind == ETypeKind::Enum)
            return Type.EnumUnderlyingTypeName != nullptr;
        return Type.Kind == ETypeKind::Struct;
    }

    bool SerializePropertyValue(FArchive& Archive, void* Value, const FPropertyValueInfo& Info, uint32_t Depth)
    {
        if (!Value || Archive.IsError() || Depth >= MaxReflectedValueDepth)
        {
            Archive.SetError();
            return false;
        }

        switch (Info.Kind)
        {
        case EPropertyValueKind::EngineObjectReference:
        {
            if (Archive.IsSaving())
            {
                if (!Info.ResolveReference)
                {
                    Archive.SetError();
                    return false;
                }
                void* Object = Info.ResolveReference(Value);
                return SerializeReference(Archive, Object);
            }

            void* Object = nullptr;
            if (!Info.AssignReference || !SerializeReference(Archive, Object) ||
                !Info.AssignReference(Value, Object))
            {
                Archive.SetError();
                return false;
            }
            return !Archive.IsError();
        }
        case EPropertyValueKind::Array:
            return SerializeArray(Archive, Value, Info.Array, Depth + 1);
        case EPropertyValueKind::Map:
            return SerializeMap(Archive, Value, Info.Map, Depth + 1);
        case EPropertyValueKind::Value:
            if (!Info.Type || !IsSupportedReflectedValueType(*Info.Type))
            {
                Archive.SetError();
                return false;
            }
            return SerializeValue(Archive, Value, *Info.Type, Depth + 1);
        default:
            Archive.SetError();
            return false;
        }
    }

    bool SerializeArray(FArchive& Archive, void* Value, const FArrayPropertyInfo& Array, uint32_t Depth)
    {
        if (!Value || Archive.IsError() || Depth >= MaxReflectedValueDepth ||
            !Array.IsArray() || !Array.Num || !Array.GetConst ||
            (Array.ElementValueInfo == nullptr && !Array.bElementsAreReferences && !Array.ElementType))
        {
            Archive.SetError();
            return false;
        }

        if ((Archive.IsSaving() && !Array.CanSave()) ||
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
                !Array.Clear || !Array.AddDefault)
            {
                Archive.SetError();
                return false;
            }

            // The destination is replaced after the count passes its safety bound. A later
            // decode failure leaves the successfully decoded prefix, matching flat arrays.
            Array.Clear(Value);
            for (uint32_t Index = 0; Index < Count; ++Index)
            {
                void* Element = Array.AddDefault(Value);
                if (!Element)
                {
                    Archive.SetError();
                    return false;
                }

                if (Array.ElementValueInfo)
                {
                    if (!SerializePropertyValue(Archive, Element, *Array.ElementValueInfo, Depth + 1))
                        return false;
                }
                else if (Array.bElementsAreReferences)
                {
                    void* Object = nullptr;
                    if (!SerializeReference(Archive, Object) ||
                        !Array.AssignReference || !Array.AssignReference(Element, Object))
                    {
                        Archive.SetError();
                        return false;
                    }
                }
                else if (!SerializeValue(Archive, Element, *Array.ElementType, Depth + 1))
                {
                    return false;
                }
            }
            return !Archive.IsError();
        }

        const int32_t Num = Array.Num(Value);
        for (int32_t Index = 0; Index < Num; ++Index)
        {
            const void* Element = Array.GetConst(Value, Index);
            if (!Element)
            {
                Archive.SetError();
                return false;
            }

            if (Array.ElementValueInfo)
            {
                if (!SerializePropertyValue(Archive, const_cast<void*>(Element), *Array.ElementValueInfo, Depth + 1))
                    return false;
            }
            else if (Array.bElementsAreReferences)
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
            else if (!SerializeValue(Archive, const_cast<void*>(Element), *Array.ElementType, Depth + 1))
            {
                return false;
            }
        }
        return !Archive.IsError();
    }

    struct FMapSaveContext
    {
        FArchive* Archive = nullptr;
        const FPropertyValueInfo* KeyValueInfo = nullptr;
        const FPropertyValueInfo* MappedValueInfo = nullptr;
        const FTypeInfo* KeyType = nullptr;
        const FTypeInfo* ValueType = nullptr;
        bool bValuesAreReferences = false;
        void* (*MapResolveValueReference)(const void*) = nullptr;
        uint32_t SerializedCount = 0;
        uint32_t Depth = 0;
    };

    void SerializeMapEntry(const void* Key, const void* Value, void* RawContext)
    {
        auto& Context = *static_cast<FMapSaveContext*>(RawContext);
        if (Context.Archive->IsError())
            return;
        if (!Key || !Value)
        {
            Context.Archive->SetError();
            return;
        }

        const bool bKeySerialized = Context.KeyValueInfo
            ? SerializePropertyValue(*Context.Archive, const_cast<void*>(Key), *Context.KeyValueInfo, Context.Depth + 1)
            : SerializeValue(*Context.Archive, const_cast<void*>(Key), *Context.KeyType, Context.Depth + 1);
        if (!bKeySerialized)
        {
            Context.Archive->SetError();
            return;
        }

        bool bValueSerialized = false;
        if (Context.MappedValueInfo)
        {
            bValueSerialized = SerializePropertyValue(
                *Context.Archive, const_cast<void*>(Value), *Context.MappedValueInfo, Context.Depth + 1);
        }
        else if (Context.bValuesAreReferences)
        {
            if (!Context.MapResolveValueReference)
            {
                Context.Archive->SetError();
                return;
            }
            void* Object = Context.MapResolveValueReference(Value);
            bValueSerialized = SerializeReference(*Context.Archive, Object);
        }
        else
        {
            bValueSerialized = Context.ValueType &&
                SerializeValue(*Context.Archive, const_cast<void*>(Value), *Context.ValueType, Context.Depth + 1);
        }

        if (!bValueSerialized)
        {
            Context.Archive->SetError();
            return;
        }
        ++Context.SerializedCount;
    }

    bool SerializeMap(FArchive& Archive, void* Value, const FMapPropertyInfo& Map, uint32_t Depth)
    {
        if (Archive.IsError() || Depth >= MaxReflectedValueDepth)
        {
            Archive.SetError();
            return false;
        }

        const FPropertyValueInfo* KeyInfo = Map.KeyValueInfo;
        const FPropertyValueInfo* MappedInfo = Map.MappedValueInfo;
        const FTypeInfo* KeyType = KeyInfo && KeyInfo->Kind == EPropertyValueKind::Value
            ? KeyInfo->Type : Map.KeyType;
        const FTypeInfo* ValueType = MappedInfo && MappedInfo->Kind == EPropertyValueKind::Value
            ? MappedInfo->Type : Map.ValueType;

        if (!Value || !Map.IsMap() || !Map.Num || !Map.ForEach || !KeyType ||
            (KeyInfo && KeyInfo->Kind != EPropertyValueKind::Value) ||
            !IsSupportedReflectedValueType(*KeyType) || Map.bKeysAreReferences ||
            (!MappedInfo && !Map.bValuesAreReferences && !ValueType) ||
            (MappedInfo && !MappedInfo->CanSave() && Archive.IsSaving()))
        {
            Archive.SetError();
            return false;
        }

        if ((Archive.IsSaving() && !Map.CanSave()) ||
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
            FMapSaveContext Context{
                &Archive, KeyInfo, MappedInfo, KeyType, ValueType,
                Map.bValuesAreReferences, Map.ResolveValueReference, 0, Depth
            };
            Map.ForEach(Value, &SerializeMapEntry, &Context);
            if (!Archive.IsError() && Context.SerializedCount != Count)
                Archive.SetError();
            return !Archive.IsError();
        }

        if (static_cast<uint64_t>(Count) > Archive.GetMaxContainerElements() ||
            Count > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
            !Map.Clear || !Map.CreateKey || !Map.DestroyKey || !Map.FindOrAdd || !Map.Contains)
        {
            Archive.SetError();
            return false;
        }

        Map.Clear(Value);
        for (uint32_t Index = 0; Index < Count; ++Index)
        {
            void* Key = Map.CreateKey();
            if (!Key)
            {
                Archive.SetError();
                return false;
            }

            const bool bKeyDecoded = KeyInfo
                ? SerializePropertyValue(Archive, Key, *KeyInfo, Depth + 1)
                : SerializeValue(Archive, Key, *KeyType, Depth + 1);
            if (!bKeyDecoded)
            {
                Map.DestroyKey(Key);
                return false;
            }

            if (Map.Contains(Value, Key))
            {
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

            if (MappedInfo)
            {
                if (!SerializePropertyValue(Archive, MappedValue, *MappedInfo, Depth + 1))
                    return false;
            }
            else if (Map.bValuesAreReferences)
            {
                void* Object = nullptr;
                if (!SerializeReference(Archive, Object) ||
                    !Map.AssignValueReference || !Map.AssignValueReference(MappedValue, Object))
                {
                    Archive.SetError();
                    return false;
                }
            }
            else if (!ValueType || !SerializeValue(Archive, MappedValue, *ValueType, Depth + 1))
            {
                Archive.SetError();
                return false;
            }
        }

        return !Archive.IsError();
    }

    constexpr uint32_t ReflectedPropertyStreamTag = 0x50524654u; // TFRP
    constexpr uint32_t CustomValueStreamTag = 0x4C415654u; // TVAL
    constexpr uint32_t ReflectedValueStreamVersion = 1u;
    constexpr uint64_t MaxReflectedPropertyPayloadBytes = 256ull * 1024ull * 1024ull;

    bool GetTypeSchemaVersion(const FTypeInfo& Type, uint32_t& OutVersion)
    {
        OutVersion = 1;
        const FString* Text = Type.Metadata.Find("Version");
        if (!Text)
            return true;
        if (Text->IsEmpty())
            return false;
        uint64_t Parsed = 0;
        for (const char* Ch = Text->CStr(); *Ch; ++Ch)
        {
            if (*Ch < '0' || *Ch > '9')
                return false;
            Parsed = Parsed * 10u + static_cast<uint64_t>(*Ch - '0');
            if (Parsed > std::numeric_limits<uint32_t>::max())
                return false;
        }
        if (Parsed == 0)
            return false;
        OutVersion = static_cast<uint32_t>(Parsed);
        return true;
    }

    std::string GetTypeIdentity(const FTypeInfo& Type)
    {
        return Type.Path.IsEmpty() ? std::string(Type.Name.CStr()) : std::string(Type.Path.CStr());
    }

    bool MakePrimitiveWireSignature(const FTypeInfo& Type, std::string& Out)
    {
#define PRIMITIVE_WIRE_SIGNATURE(CppType, WireName) \
        if (Type.Name == QualifiedTypeName<CppType>()) { Out = "P:" WireName; return true; }

        PRIMITIVE_WIRE_SIGNATURE(bool, "bool8")
        if (Type.Name == QualifiedTypeName<char>())
        {
            Out = std::is_signed_v<char> ? "P:i8" : "P:u8";
            return true;
        }
        PRIMITIVE_WIRE_SIGNATURE(signed char, "i8")
        PRIMITIVE_WIRE_SIGNATURE(unsigned char, "u8")
        if (Type.Name == QualifiedTypeName<wchar_t>())
        {
            Out = std::is_signed_v<wchar_t> ? "P:wchar32s" : "P:wchar32u";
            return true;
        }
        PRIMITIVE_WIRE_SIGNATURE(char8_t, "char8")
        PRIMITIVE_WIRE_SIGNATURE(char16_t, "char16")
        PRIMITIVE_WIRE_SIGNATURE(char32_t, "char32")
        PRIMITIVE_WIRE_SIGNATURE(short, "i16")
        PRIMITIVE_WIRE_SIGNATURE(unsigned short, "u16")
        PRIMITIVE_WIRE_SIGNATURE(int, "i32")
        PRIMITIVE_WIRE_SIGNATURE(unsigned int, "u32")
        PRIMITIVE_WIRE_SIGNATURE(long, "i64")
        PRIMITIVE_WIRE_SIGNATURE(unsigned long, "u64")
        PRIMITIVE_WIRE_SIGNATURE(long long, "i64")
        PRIMITIVE_WIRE_SIGNATURE(unsigned long long, "u64")
        PRIMITIVE_WIRE_SIGNATURE(float, "f32")
        PRIMITIVE_WIRE_SIGNATURE(double, "f64")

#undef PRIMITIVE_WIRE_SIGNATURE
        return false;
    }

    bool GetEnumWireSignature(const FTypeInfo& Type, std::string& Out)
    {
        if (Type.EnumUnderlyingTypeName == QualifiedTypeName<char>() ||
            Type.EnumUnderlyingTypeName == QualifiedTypeName<signed char>())
            Out = Type.bEnumUnderlyingSigned ? "i8" : "u8";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<unsigned char>() ||
                 Type.EnumUnderlyingTypeName == QualifiedTypeName<char8_t>())
            Out = "u8";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<char16_t>() ||
                 Type.EnumUnderlyingTypeName == QualifiedTypeName<unsigned short>())
            Out = "u16";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<short>())
            Out = "i16";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<char32_t>())
            Out = "u32";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<wchar_t>())
            Out = Type.bEnumUnderlyingSigned ? "i32" : "u32";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<int>())
            Out = "i32";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<unsigned int>())
            Out = "u32";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<long>() ||
                 Type.EnumUnderlyingTypeName == QualifiedTypeName<long long>())
            Out = "i64";
        else if (Type.EnumUnderlyingTypeName == QualifiedTypeName<unsigned long>() ||
                 Type.EnumUnderlyingTypeName == QualifiedTypeName<unsigned long long>())
            Out = "u64";
        else
            return false;
        return true;
    }

    bool MakeTypeWireSignature(const FTypeInfo& Type, std::string& Out)
    {
        const std::string Identity = GetTypeIdentity(Type);
        if (Identity.empty())
            return false;
        switch (Type.Kind)
        {
        case ETypeKind::Primitive:
            return MakePrimitiveWireSignature(Type, Out);
        case ETypeKind::Enum:
        {
            std::string Underlying;
            if (!GetEnumWireSignature(Type, Underlying))
                return false;
            Out = "E:" + Identity + "#" + Underlying;
            return true;
        }
        case ETypeKind::Struct:
            Out = "S:" + Identity;
            if (Type.SerializeCustom)
            {
                uint32_t Version = 0;
                if (!GetTypeSchemaVersion(Type, Version))
                    return false;
                Out += "#opaque:" + std::to_string(Version);
            }
            break;
        case ETypeKind::Class: Out = "C:" + Identity; break;
        default: return false;
        }
        return true;
    }

    bool MakeValueWireSignature(const FPropertyValueInfo& Info, std::string& Out)
    {
        switch (Info.Kind)
        {
        case EPropertyValueKind::EngineObjectReference:
            Out = "ObjectReference";
            return true;
        case EPropertyValueKind::Value:
            return Info.Type && MakeTypeWireSignature(*Info.Type, Out);
        case EPropertyValueKind::Array:
        {
            if (!Info.Array.ElementValueInfo) return false;
            std::string Element;
            if (!MakeValueWireSignature(*Info.Array.ElementValueInfo, Element)) return false;
            Out = "Array<" + Element + ">";
            return true;
        }
        case EPropertyValueKind::Map:
        {
            if (!Info.Map.KeyValueInfo || !Info.Map.MappedValueInfo) return false;
            std::string Key, Mapped;
            if (!MakeValueWireSignature(*Info.Map.KeyValueInfo, Key) ||
                !MakeValueWireSignature(*Info.Map.MappedValueInfo, Mapped)) return false;
            Out = "Map<" + Key + "," + Mapped + ">";
            return true;
        }
        default: return false;
        }
    }

    bool MakePropertyWireSignature(const FPropertyInfo& Property, std::string& Out)
    {
        if (Property.Reference != EPropertyReference::None)
        {
            Out = "ObjectReference";
            return true;
        }
        if (Property.Array.IsArray())
        {
            if (!Property.Array.ElementValueInfo) return false;
            std::string Element;
            if (!MakeValueWireSignature(*Property.Array.ElementValueInfo, Element)) return false;
            Out = "Array<" + Element + ">";
            return true;
        }
        if (Property.Map.IsMap())
        {
            if (!Property.Map.KeyValueInfo || !Property.Map.MappedValueInfo) return false;
            std::string Key, Mapped;
            if (!MakeValueWireSignature(*Property.Map.KeyValueInfo, Key) ||
                !MakeValueWireSignature(*Property.Map.MappedValueInfo, Mapped)) return false;
            Out = "Map<" + Key + "," + Mapped + ">";
            return true;
        }
        return Property.Type && MakeTypeWireSignature(*Property.Type, Out);
    }

    bool SerializeReflectedProperty(FArchive& Archive, void* Owner,
        const FPropertyInfo& Property, uint32_t Depth)
    {
        if (!Owner || !Property.GetConst || Archive.IsError())
        {
            Archive.SetError();
            return false;
        }

        if (Property.Reference != EPropertyReference::None)
        {
            if (Archive.IsSaving())
            {
                if (!Property.ResolveReference) { Archive.SetError(); return false; }
                void* Object = Property.ResolveReference(Owner);
                return SerializeReference(Archive, Object);
            }
            if (!Property.GetMutable || !Property.AssignReference)
            {
                Archive.SetError();
                return false;
            }
            void* Object = nullptr;
            if (!SerializeReference(Archive, Object) || !Property.AssignReference(Owner, Object))
            {
                Archive.SetError();
                return false;
            }
            return !Archive.IsError();
        }

        void* Member = Archive.IsSaving()
            ? const_cast<void*>(Property.GetConst(Owner))
            : (Property.GetMutable ? Property.GetMutable(Owner) : nullptr);
        if (!Member)
        {
            Archive.SetError();
            return false;
        }
        if (Property.Array.IsArray())
            return SerializeArray(Archive, Member, Property.Array, Depth + 1);
        if (Property.Map.IsMap())
            return SerializeMap(Archive, Member, Property.Map, Depth + 1);
        if (!Property.Type)
        {
            Archive.SetError();
            return false;
        }
        return SerializeValue(Archive, Member, *Property.Type, Depth + 1);
    }

    const FPropertyInfo* FindSerializedProperty(
        const FTypeInfo& Type, const FString& Name, bool& bAmbiguous)
    {
        bAmbiguous = false;
        if (const FPropertyInfo* Exact = Type.FindProperty(Name.CStr()))
            return Exact;
        const FPropertyInfo* Match = nullptr;
        for (const FPropertyInfo& Property : Type.Properties)
        {
            const FString* FormerName = Property.Metadata.Find("FormerName");
            if (!FormerName || FormerName->IsEmpty() || *FormerName != Name.CStr())
                continue;
            if (Match)
            {
                bAmbiguous = true;
                return nullptr;
            }
            Match = &Property;
        }
        return Match;
    }

    bool SerializeCustomStruct(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        if (!Value || !Type.SerializeCustom)
        {
            Archive.SetError();
            return false;
        }
        uint32_t SchemaVersion = 0;
        if (!GetTypeSchemaVersion(Type, SchemaVersion))
        {
            Archive.SetError();
            return false;
        }
        FString TypePath(GetTypeIdentity(Type).c_str());

        if (Archive.IsSaving())
        {
            TArray<uint8_t> Payload;
            FMemoryWriter Writer(Payload);
            Archive.CopySettingsTo(Writer);
            if (!Type.SerializeCustom(Writer, Value) || Writer.IsError() ||
                static_cast<uint64_t>(Payload.Num()) > MaxReflectedPropertyPayloadBytes)
            {
                Archive.SetError();
                return false;
            }
            uint32_t Tag = CustomValueStreamTag;
            uint32_t Version = ReflectedValueStreamVersion;
            uint64_t Size = static_cast<uint64_t>(Payload.Num());
            Archive << Tag;
            Archive << Version;
            Archive << TypePath;
            Archive << SchemaVersion;
            Archive << Size;
            if (Archive.IsError()) return false;
            Archive.SerializeBytes(Payload.GetData(), Size);
            return !Archive.IsError();
        }

        uint32_t Tag = 0, Version = 0, StoredSchema = 0;
        uint64_t Size = 0;
        FString StoredPath;
        Archive << Tag;
        Archive << Version;
        Archive << StoredPath;
        Archive << StoredSchema;
        Archive << Size;
        if (Archive.IsError() || Tag != CustomValueStreamTag ||
            Version != ReflectedValueStreamVersion || StoredPath != TypePath ||
            StoredSchema != SchemaVersion || Size > MaxReflectedPropertyPayloadBytes ||
            Size > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
        {
            Archive.SetError();
            return false;
        }
        TArray<uint8_t> Payload;
        Payload.SetNum(static_cast<int32_t>(Size));
        Archive.SerializeBytes(Payload.GetData(), Size);
        if (Archive.IsError()) return false;
        FMemoryReader Reader(Payload);
        Archive.CopySettingsTo(Reader);
        if (!Type.SerializeCustom(Reader, Value) || Reader.IsError() || !Reader.IsAtEnd())
        {
            Archive.SetError();
            return false;
        }
        return !Archive.IsError();
    }

    bool SerializeProperties(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth)
    {
        if (!Value || Archive.IsError() || Depth >= MaxReflectedValueDepth ||
            (Type.Kind != ETypeKind::Struct && Type.Kind != ETypeKind::Class))
        {
            Archive.SetError();
            return false;
        }
        if (Type.Kind == ETypeKind::Struct && Type.Name == QualifiedTypeName<FString>())
        {
            Archive << *static_cast<FString*>(Value);
            return !Archive.IsError();
        }

        uint32_t CurrentSchema = 0;
        if (!GetTypeSchemaVersion(Type, CurrentSchema))
        {
            Archive.SetError();
            return false;
        }
        FString TypePath(GetTypeIdentity(Type).c_str());

        if (Archive.IsSaving())
        {
            std::vector<const FPropertyInfo*> Properties;
            Properties.reserve(static_cast<size_t>(Type.Properties.Num()));
            for (const FPropertyInfo& Property : Type.Properties)
                if (ShouldSerializeReflectedProperty(Archive, Property))
                    Properties.push_back(&Property);
            std::sort(Properties.begin(), Properties.end(),
                [](const FPropertyInfo* A, const FPropertyInfo* B)
                { return std::string(A->Name.CStr()) < std::string(B->Name.CStr()); });

            if (Properties.size() > Archive.GetMaxContainerElements() ||
                Properties.size() > std::numeric_limits<uint32_t>::max())
            {
                Archive.SetError();
                return false;
            }
            uint32_t Tag = ReflectedPropertyStreamTag;
            uint32_t Version = ReflectedValueStreamVersion;
            uint32_t Count = static_cast<uint32_t>(Properties.size());
            Archive << Tag;
            Archive << Version;
            Archive << TypePath;
            Archive << CurrentSchema;
            Archive << Count;
            if (Archive.IsError()) return false;

            uint64_t TotalPayloadBytes = 0;
            for (const FPropertyInfo* Property : Properties)
            {
                std::string Signature;
                if (!Property || !MakePropertyWireSignature(*Property, Signature))
                {
                    Archive.SetError();
                    return false;
                }
                TArray<uint8_t> Payload;
                FMemoryWriter Writer(Payload);
                Archive.CopySettingsTo(Writer);
                if (!SerializeReflectedProperty(Writer, Value, *Property, Depth + 1) ||
                    Writer.IsError())
                {
                    Archive.SetError();
                    return false;
                }
                const uint64_t PayloadSize = static_cast<uint64_t>(Payload.Num());
                if (PayloadSize > MaxReflectedPropertyPayloadBytes - TotalPayloadBytes)
                {
                    Archive.SetError();
                    return false;
                }
                TotalPayloadBytes += PayloadSize;
                FString Name = Property->Name;
                FString TypeName(Signature.c_str());
                uint64_t Size = PayloadSize;
                Archive << Name;
                Archive << TypeName;
                Archive << Size;
                if (Archive.IsError()) return false;
                Archive.SerializeBytes(Payload.GetData(), Size);
                if (Archive.IsError()) return false;
            }
            return !Archive.IsError();
        }

        uint32_t Tag = 0, Version = 0, StoredSchema = 0, Count = 0;
        FString StoredPath;
        Archive << Tag;
        Archive << Version;
        Archive << StoredPath;
        Archive << StoredSchema;
        Archive << Count;
        if (Archive.IsError() || Tag != ReflectedPropertyStreamTag ||
            Version != ReflectedValueStreamVersion || StoredPath != TypePath ||
            StoredSchema == 0 || StoredSchema > CurrentSchema ||
            static_cast<uint64_t>(Count) > Archive.GetMaxContainerElements())
        {
            Archive.SetError();
            return false;
        }

        std::unordered_set<std::string> SeenNames;
        std::unordered_set<const FPropertyInfo*> SeenProperties;
        uint64_t TotalPayloadBytes = 0;
        for (uint32_t Index = 0; Index < Count; ++Index)
        {
            FString Name, StoredSignature;
            uint64_t Size = 0;
            Archive << Name;
            Archive << StoredSignature;
            Archive << Size;
            if (Archive.IsError() || Name.IsEmpty() ||
                Size > MaxReflectedPropertyPayloadBytes - TotalPayloadBytes ||
                Size > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
            {
                Archive.SetError();
                return false;
            }
            TotalPayloadBytes += Size;
            if (!SeenNames.insert(Name.CStr()).second)
            {
                Archive.SetError();
                return false;
            }

            TArray<uint8_t> Payload;
            Payload.SetNum(static_cast<int32_t>(Size));
            Archive.SerializeBytes(Payload.GetData(), Size);
            if (Archive.IsError()) return false;

            bool bAmbiguous = false;
            const FPropertyInfo* Property = FindSerializedProperty(Type, Name, bAmbiguous);
            if (bAmbiguous)
            {
                Archive.SetError();
                return false;
            }
            if (!Property || !ShouldSerializeReflectedProperty(Archive, *Property))
                continue;
            if (!SeenProperties.insert(Property).second)
            {
                Archive.SetError();
                return false;
            }

            std::string CurrentSignature;
            if (!MakePropertyWireSignature(*Property, CurrentSignature) ||
                StoredSignature != CurrentSignature)
            {
                Archive.SetError();
                return false;
            }
            FMemoryReader Reader(Payload);
            Archive.CopySettingsTo(Reader);
            if (!SerializeReflectedProperty(Reader, Value, *Property, Depth + 1) ||
                Reader.IsError() || !Reader.IsAtEnd())
            {
                Archive.SetError();
                return false;
            }
        }
        // Missing current properties retain the values established by construction.
        return !Archive.IsError();
    }

    bool SerializeStruct(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth)
    {
        if (Type.Kind != ETypeKind::Struct)
        {
            Archive.SetError();
            return false;
        }
        if (Type.SerializeCustom)
            return SerializeCustomStruct(Archive, Value, Type);
        return SerializeProperties(Archive, Value, Type, Depth + 1);
    }

    bool SerializeValue(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth)
    {
        if (!Value || Archive.IsError() || Depth >= MaxReflectedValueDepth)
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
                return SerializeStruct(Archive, Value, Type, Depth + 1);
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
