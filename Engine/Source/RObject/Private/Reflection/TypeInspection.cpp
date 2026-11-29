#include "Reflection/TypeInspection.h"
#include "Containers/String.h"
#include "Logging/Log.h"
#include <cstdio>

namespace
{
    RObject_API const char* KindName(ETypeKind Kind)
    {
        switch (Kind)
        {
        case ETypeKind::Primitive:
            return "Primitive";
        case ETypeKind::Enum:
            return "Enum";
        case ETypeKind::Struct:
            return "Struct";
        case ETypeKind::Class:
            return "Class";
        }
        return "Unknown";
    }

    FString NumberToString(std::size_t Value)
    {
        char Buffer[32];
        std::snprintf(Buffer, sizeof(Buffer), "%zu", Value);
        return FString(Buffer);
    }
}

namespace ReflectionInspection
{
    RObject_API FString Describe(const FTypeInfo& Type)
    {
        FString Text;
        Text.Append("Type ");
        Text.Append(Type.Name.CStr());
        Text.Append(" (module ");
        Text.Append(Type.OwningModule.CStr());
        Text.Append(") kind ");
        Text.Append(KindName(Type.Kind));
        Text.Append(" size ");
        Text.Append(NumberToString(Type.Size));
        Text.Append(" alignment ");
        Text.Append(NumberToString(Type.Alignment));

        for (const FPropertyInfo& Property : Type.Properties)
        {
            Text.Append("\n  property ");
            Text.Append(Property.Name.CStr());
            Text.Append(" -> type ");
            Text.Append(Property.Type ? Property.Type->Name.CStr() : (Property.TypeName ? Property.TypeName : "<unresolved>"));
            Text.Append(" (");
            Text.Append(Property.Type ? KindName(Property.Type->Kind) : "<unresolved>");
            Text.Append(") read-only ");
            Text.Append(Property.IsReadOnly() ? "true" : "false");
        }

        return Text;
    }
}