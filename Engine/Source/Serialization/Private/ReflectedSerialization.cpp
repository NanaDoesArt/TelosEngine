#include "Serialization.h"
#include "Templates/TypeName.h"

#include <cstring>
#include <limits>

namespace
{
    constexpr uint32_t MaxReflectedValueDepth = 256;
    bool SerializeValue(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth = 0);
    bool SerializePropertyValue(FArchive& Archive, void* Value, const FPropertyValueInfo& Info, uint32_t Depth = 0);
    bool SerializeArray(FArchive& Archive, void* Value, const FArrayPropertyInfo& Array, uint32_t Depth = 0);
    bool SerializeMap(FArchive& Archive, void* Value, const FMapPropertyInfo& Map, uint32_t Depth = 0);
    bool SerializeProperties(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth = 0);
    bool SerializeStruct(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth = 0);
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
            if (!Info.Type || !IsSupportedMapValueType(*Info.Type))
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
            !IsSupportedMapValueType(*KeyType) || Map.bKeysAreReferences ||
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

    bool SerializeProperties(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth)
    {
        if (!Value || Archive.IsError() || Depth >= MaxReflectedValueDepth ||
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
                if (!SerializeArray(Archive, MemberValue, Property.Array, Depth + 1))
                    return false;
                continue;
            }
            if (Property.Map.IsMap())
            {
                if (!SerializeMap(Archive, MemberValue, Property.Map, Depth + 1))
                    return false;
                continue;
            }

            if (!Property.Type || !SerializeValue(Archive, MemberValue, *Property.Type, Depth + 1))
                return false;
        }

        return !Archive.IsError();
    }

    bool SerializeStruct(FArchive& Archive, void* Value, const FTypeInfo& Type, uint32_t Depth)
    {
        if (Type.Kind != ETypeKind::Struct)
        {
            Archive.SetError();
            return false;
        }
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
