#include "Reflection/CodeGeneration.h"
#include "Logging/Log.h"

namespace
{
    const char* KindToken(ETypeKind Kind)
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
        return nullptr;
    }

    void AppendChar(FString& Text, char Character)
    {
        const char One[2] = { Character, '\0' };
        Text.Append(One);
    }

    // Appends Value as a C++ string literal. Property names and module names are
    // author-supplied text, so a quote, a backslash or a control character must not be
    // able to break out of the literal and produce invalid source.
    void AppendQuoted(FString& Text, const char* Value)
    {
        Text.Append("\"");
        for (const char* Cursor = Value; *Cursor; ++Cursor)
        {
            switch (*Cursor)
            {
            case '\\':
                Text.Append("\\\\");
                break;
            case '"':
                Text.Append("\\\"");
                break;
            case '\n':
                Text.Append("\\n");
                break;
            case '\r':
                Text.Append("\\r");
                break;
            case '\t':
                Text.Append("\\t");
                break;
            default:
                AppendChar(Text, *Cursor);
                break;
            }
        }
        Text.Append("\"");
    }
}

namespace ReflectionCodegen
{
    RObject_API FString EmitRegistration(const FTypeInfo& Type)
    {
        if (Type.SourceTypeName.IsEmpty())
        {
            VENGINE_LOG(
                LogCore,
                Warning,
                "[ReflectionCodegen] Cannot emit '{}': the descriptor carries no source type token. "
                "Register it through the RREFLECT_* macros, or set SourceTypeName, to make it emittable.",
                Type.Name.CStr()
            );
            return FString();
        }

        for (const FPropertyInfo& Property : Type.Properties)
        {
            if (Property.SourceOwnerName.IsEmpty() || Property.SourceMemberName.IsEmpty())
            {
                VENGINE_LOG(
                    LogCore,
                    Warning,
                    "[ReflectionCodegen] Cannot emit '{}': property '{}' carries no source tokens.",
                    Type.Name.CStr(),
                    Property.Name.CStr()
                );
                return FString();
            }
        }

        const char* Kind = KindToken(Type.Kind);
        if (!Kind)
        {
            VENGINE_LOG(
                LogCore,
                Warning,
                "[ReflectionCodegen] Cannot emit '{}': the descriptor has no valid kind.",
                Type.Name.CStr()
            );
            return FString();
        }

        FString Text;
        Text.Append("// Reflection registration for '");
        Text.Append(Type.Name.CStr());
        Text.Append("' (module '");
        Text.Append(Type.OwningModule.CStr());
        Text.Append("').\n");

        const bool bHasProperties = Type.Properties.Num() > 0;
        Text.Append(bHasProperties ? "RREFLECT_TYPE_WITH_PROPERTIES(\n    " : "RREFLECT_TYPE_WITH_KIND(\n    ");
        Text.Append(Type.SourceTypeName.CStr());
        Text.Append(",\n    ");
        AppendQuoted(Text, Type.OwningModule.CStr());
        Text.Append(",\n    ETypeKind::");
        Text.Append(Kind);

        if (!bHasProperties)
        {
            Text.Append("\n);\n");
            return Text;
        }

        Text.Append(",\n");
        for (int32_t Index = 0; Index < Type.Properties.Num(); ++Index)
        {
            const FPropertyInfo& Property = Type.Properties[Index];
            Text.Append("    RREFLECT_PROPERTY(");
            Text.Append(Property.SourceOwnerName.CStr());
            Text.Append(", ");
            Text.Append(Property.SourceMemberName.CStr());
            Text.Append(", ");
            AppendQuoted(Text, Property.Name.CStr());
            Text.Append(Index + 1 < Type.Properties.Num() ? "),\n" : ")\n");
        }

        Text.Append(");\n");
        return Text;
    }
}