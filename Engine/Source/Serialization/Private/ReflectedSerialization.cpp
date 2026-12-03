#include "Serialization.h"
#include "Templates/TypeName.h"

namespace
{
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

    bool SerializeStruct(FArchive& Archive, void* Value, const FTypeInfo& Type)
    {
        if (!Value || Type.Kind != ETypeKind::Struct)
        {
            Archive.SetError();
            return false;
        }

        // FString is a reflected struct with a deliberately opaque implementation.
        // Its public serialization contract is its string value, not its internal layout.
        if (Type.Name == QualifiedTypeName<FString>())
        {
            Archive << *static_cast<FString*>(Value);
            return !Archive.IsError();
        }

        for (const FPropertyInfo& Property : Type.Properties)
        {
            if (Archive.IsError())
                return false;

            if (Property.Reference != EPropertyReference::None ||
                !Property.GetConst || !Property.Type)
            {
                Archive.SetError();
                return false;
            }

            void* MemberValue = nullptr;
            if (Archive.IsSaving())
            {
                MemberValue = const_cast<void*>(Property.GetConst(Value));
            }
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

            switch (Property.Type->Kind)
            {
                case ETypeKind::Primitive:
                    if (!SerializePrimitive(Archive, MemberValue, *Property.Type))
                        return false;
                    break;

                case ETypeKind::Struct:
                    if (!SerializeStruct(Archive, MemberValue, *Property.Type))
                        return false;
                    break;

                case ETypeKind::Enum:
                case ETypeKind::Class:
                default:
                    Archive.SetError();
                    return false;
            }
        }

        return !Archive.IsError();
    }
}

bool SerializeReflected(FArchive& Archive, void* Value, const FTypeInfo& Type)
{
    if (Archive.IsError() || !Value || Type.Kind != ETypeKind::Struct)
    {
        Archive.SetError();
        return false;
    }

    return SerializeStruct(Archive, Value, Type);
}
