#include "CodeGeneration.h"
#include "Logging/Log.h"
#include <cstddef>
#include <cstring>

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

    // '\ooo' with exactly three octal digits. Unlike '\x', an octal escape stops after
    // three digits, so a following '0'-'9', 'a'-'f' or 'A'-'F' cannot silently extend it.
    void AppendOctalEscape(FString& Text, char Value)
    {
        const unsigned int Byte = static_cast<unsigned char>(Value);
        char Escape[5];
        Escape[0] = '\\';
        Escape[1] = static_cast<char>('0' + ((Byte >> 6) & 0x7));
        Escape[2] = static_cast<char>('0' + ((Byte >> 3) & 0x7));
        Escape[3] = static_cast<char>('0' + (Byte & 0x7));
        Escape[4] = '\0';
        Text.Append(Escape);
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
                if (static_cast<unsigned char>(*Cursor) < 0x20 ||
                    static_cast<unsigned char>(*Cursor) == 0x7F)
                {
                    AppendOctalEscape(Text, *Cursor);
                }
                else
                {
                    AppendChar(Text, *Cursor);
                }
                break;
            }
        }
        Text.Append("\"");
    }

    void AppendMetadataExpression(FString& Text, const FMetadata& Metadata)
    {
        Text.Append("MakeMetadata({");
        for (int32_t Index = 0; Index < Metadata.Num(); ++Index)
        {
            if (Index > 0)
                Text.Append(", ");

            const FMetadataEntry& Entry = Metadata.Entries[Index];
            Text.Append("FMetadataEntry{FString(");
            AppendQuoted(Text, Entry.Name.CStr());
            Text.Append("), FString(");
            AppendQuoted(Text, Entry.Value.CStr());
            Text.Append(")}");
        }
        Text.Append("})");
    }

    bool IsIdentifierCharacter(char Character)
    {
        return (Character >= 'a' && Character <= 'z') ||
            (Character >= 'A' && Character <= 'Z') ||
            (Character >= '0' && Character <= '9') || Character == '_';
    }

    // In-class overload signatures are captured inside the class, where ThisClass is
    // available. Generated registration is emitted at namespace scope, so replace that
    // identifier token with the recorded, fully-qualified owner name.
    void AppendOwnerQualifiedSignature(FString& Text, const FString& Signature, const FString& OwnerName)
    {
        constexpr char Token[] = "ThisClass";
        constexpr std::size_t TokenLength = sizeof(Token) - 1;
        const char* Source = Signature.CStr();
        for (std::size_t Index = 0; Source[Index] != '\0';)
        {
            const bool bTokenMatches = std::strncmp(Source + Index, Token, TokenLength) == 0;
            const bool bLeftBoundary = Index == 0 || !IsIdentifierCharacter(Source[Index - 1]);
            const bool bRightBoundary = bTokenMatches && !IsIdentifierCharacter(Source[Index + TokenLength]);
            if (bTokenMatches && bLeftBoundary && bRightBoundary)
            {
                Text.Append(OwnerName.CStr());
                Index += TokenLength;
            }
            else
            {
                AppendChar(Text, Source[Index]);
                ++Index;
            }
        }
    }

    // Appends Value as inert text for a generated comment. Comments are display-only, so
    // the text may be lossy; it must never start a new source line, continue one with a
    // trailing backslash, or form a comment terminator. Control characters and backslashes
    // become spaces, and a '*' followed by '/' gets a space between the two.
    void AppendCommentText(FString& Text, const char* Value)
    {
        char Previous = '\0';
        for (const char* Cursor = Value; *Cursor; ++Cursor)
        {
            const unsigned char Byte = static_cast<unsigned char>(*Cursor);
            const char Character =
                (Byte < 0x20 || Byte == 0x7F || *Cursor == '\\') ? ' ' : *Cursor;

            if (Previous == '*' && Character == '/')
            {
                AppendChar(Text, ' ');
            }
            AppendChar(Text, Character);
            Previous = Character;
        }
    }

    bool HasParameterNames(const FFunctionInfo& Function)
    {
        for (const FParameterInfo& Parameter : Function.Parameters)
        {
            if (!Parameter.Name.IsEmpty())
            {
                return true;
            }
        }
        return false;
    }

    // Appends one function in the shortest macro form that reproduces it, without the closing
    // parenthesis (the caller decides between "," and nothing).
    void AppendFunctionOpen(FString& Text, const FFunctionInfo& Function)
    {
        // A recorded signature selects a single overload unambiguously. Emit it even when the
        // source identifier is not shared, because the compiler cannot resolve a bare member
        // pointer for a function that is itself one member of an overload set.
        if (!Function.SourceSignature.IsEmpty())
        {
            Text.Append("    RREFLECT_FUNCTION_OVERLOAD_OF(");
            Text.Append(Function.SourceOwnerName.CStr());
            Text.Append(", ");
            Text.Append(Function.SourceFunctionName.CStr());
            Text.Append(", ");
            AppendQuoted(Text, Function.Name.CStr());
            Text.Append(", ");
            AppendOwnerQualifiedSignature(Text, Function.SourceSignature, Function.SourceOwnerName);
            return;
        }

        if (HasParameterNames(Function))
        {
            // Every parameter gets a string, including the ones whose name is empty: the macro
            // takes one name per parameter or none at all.
            Text.Append("    RREFLECT_FUNCTION_PARAMETERS(");
            Text.Append(Function.SourceOwnerName.CStr());
            Text.Append(", ");
            Text.Append(Function.SourceFunctionName.CStr());
            Text.Append(", ");
            AppendQuoted(Text, Function.Name.CStr());
            for (const FParameterInfo& Parameter : Function.Parameters)
            {
                Text.Append(", ");
                AppendQuoted(Text, Parameter.Name.CStr());
            }
            return;
        }

        Text.Append("    RREFLECT_FUNCTION(");
        Text.Append(Function.SourceOwnerName.CStr());
        Text.Append(", ");
        Text.Append(Function.SourceFunctionName.CStr());
        if (!(Function.Name == Function.SourceFunctionName.CStr()))
        {
            Text.Append(", ");
            AppendQuoted(Text, Function.Name.CStr());
        }
    }
}

namespace ReflectionCodegen
{
    Reflection_API FString EmitRegistration(const FTypeInfoHandle& TypeHandle)
    {
        if (!TypeHandle)
            return FString();
        const FTypeInfo& Type = *TypeHandle;
        if (Type.SourceTypeName.IsEmpty())
        {
            TELOS_LOG(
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
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[ReflectionCodegen] Cannot emit '{}': property '{}' carries no source tokens.",
                    Type.Name.CStr(),
                    Property.Name.CStr()
                );
                return FString();
            }
        }

        for (int32_t Index = 0; Index < Type.Functions.Num(); ++Index)
        {
            const FFunctionInfo& Function = Type.Functions[Index];
            if (Function.SourceOwnerName.IsEmpty() || Function.SourceFunctionName.IsEmpty())
            {
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[ReflectionCodegen] Cannot emit '{}': function '{}' carries no source tokens.",
                    Type.Name.CStr(),
                    Function.Name.CStr()
                );
                return FString();
            }

            // Two functions with one source identifier are an overload set. The descriptor can
            // only be re-emitted when both sides record the signature that selects them.
            for (int32_t Other = Index + 1; Other < Type.Functions.Num(); ++Other)
            {
                const FFunctionInfo& Candidate = Type.Functions[Other];
                if (Candidate.SourceOwnerName == Function.SourceOwnerName &&
                    Candidate.SourceFunctionName == Function.SourceFunctionName &&
                    (Function.SourceSignature.IsEmpty() || Candidate.SourceSignature.IsEmpty()))
                {
                    TELOS_LOG(
                        LogCore,
                        Warning,
                        "[ReflectionCodegen] Cannot emit '{}': '{}' and '{}' are overloads of '{}', and at least "
                        "one descriptor does not record which signature it is.",
                        Type.Name.CStr(),
                        Function.Name.CStr(),
                        Candidate.Name.CStr(),
                        Function.SourceFunctionName.CStr()
                    );
                    return FString();
                }
            }
        }

        const char* Kind = KindToken(Type.Kind);
        if (!Kind)
        {
            TELOS_LOG(
                LogCore,
                Warning,
                "[ReflectionCodegen] Cannot emit '{}': the descriptor has no valid kind.",
                Type.Name.CStr()
            );
            return FString();
        }

        FString Text;
        Text.Append("// Reflection registration for '");
        AppendCommentText(Text, Type.Name.CStr());
        Text.Append("' (module '");
        AppendCommentText(Text, Type.OwningModule.CStr());
        Text.Append("').\n");

        const bool bHasProperties = Type.Properties.Num() > 0;
        const bool bHasFunctions = Type.Functions.Num() > 0;
        const bool bHasTypeMetadata = !Type.Metadata.IsEmpty();

        if (bHasTypeMetadata)
        {
            Text.Append("RegisterReflectedTypeWithMetadata<");
            Text.Append(Type.SourceTypeName.CStr());
            Text.Append(">(FString(");
            AppendQuoted(Text, Type.OwningModule.CStr());
            Text.Append("),\n    ETypeKind::");
            Text.Append(Kind);
            Text.Append(", ");
            AppendQuoted(Text, Type.SourceTypeName.CStr());
            Text.Append(", ");
            AppendMetadataExpression(Text, Type.Metadata);
        }
        else
        {
            // WITH_PROPERTIES is kept for property-only types so existing output does not change;
            // WITH_MEMBERS accepts both lists.
            const char* Opening = "RREFLECT_TYPE_WITH_KIND(\n    ";
            if (bHasFunctions)
                Opening = "RREFLECT_TYPE_WITH_MEMBERS(\n    ";
            else if (bHasProperties)
                Opening = "RREFLECT_TYPE_WITH_PROPERTIES(\n    ";

            Text.Append(Opening);
            Text.Append(Type.SourceTypeName.CStr());
            Text.Append(",\n    ");
            AppendQuoted(Text, Type.OwningModule.CStr());
            Text.Append(",\n    ETypeKind::");
            Text.Append(Kind);
        }

        if (!bHasProperties && !bHasFunctions)
        {
            Text.Append(bHasTypeMetadata ? ");\n" : "\n);\n");
            return Text;
        }

        Text.Append(",\n");

        // One list for both kinds of member: only the very last entry has no trailing comma.
        const int32_t EntryCount = Type.Properties.Num() + Type.Functions.Num();
        int32_t Emitted = 0;
        const auto EndEntry = [&Text, &Emitted, EntryCount]()
        {
            ++Emitted;
            Text.Append(Emitted < EntryCount ? ",\n" : "\n");
        };

        for (const FPropertyInfo& Property : Type.Properties)
        {
            // A reference property must come back as a reference property: re-emitted as a plain
            // value it would register a different member.
            const bool bHasMetadata = !Property.Metadata.IsEmpty();
            if (bHasMetadata)
                Text.Append("    WithMetadata(");
            Text.Append(
                Property.Reference != EPropertyReference::None
                    ? "RREFLECT_PROPERTY_REF("
                    : "RREFLECT_PROPERTY(");
            Text.Append(Property.SourceOwnerName.CStr());
            Text.Append(", ");
            Text.Append(Property.SourceMemberName.CStr());
            Text.Append(", ");
            AppendQuoted(Text, Property.Name.CStr());
            Text.Append(")");
            if (bHasMetadata)
            {
                Text.Append(", ");
                AppendMetadataExpression(Text, Property.Metadata);
                Text.Append(")");
            }
            EndEntry();
        }

        for (const FFunctionInfo& Function : Type.Functions)
        {
            const bool bHasMetadata = !Function.Metadata.IsEmpty();
            if (bHasMetadata)
                Text.Append("    WithMetadata(");
            AppendFunctionOpen(Text, Function);
            Text.Append(")");
            if (bHasMetadata)
            {
                Text.Append(", ");
                AppendMetadataExpression(Text, Function.Metadata);
                Text.Append(")");
            }
            EndEntry();
        }

        Text.Append(");\n");
        return Text;
    }
}
