#include "TypeInspection.h"
#include "Containers/String.h"
#include "Logging/Log.h"
#include <cstdio>

namespace
{
    // Internal to this translation unit: not exported, so it must not carry Reflection_API.
    const char* KindName(ETypeKind Kind)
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

    // The value type's name: the registered descriptor's when it has resolved, otherwise the
    // interned name the registration helper recorded. Null means a void pointee.
    const char* ValueTypeName(const FTypeInfo* Type, const char* TypeName)
    {
        if (Type)
        {
            return Type->Name.CStr();
        }
        return TypeName ? TypeName : "void";
    }

    void AppendPropertyValueType(FString& Text, const FPropertyValueInfo& Value)
    {
        switch (Value.Kind)
        {
        case EPropertyValueKind::EngineObjectReference:
            Text.Append("engine object");
            break;
        case EPropertyValueKind::Array:
            Text.Append("array of ");
            if (Value.Array.ElementValueInfo)
                AppendPropertyValueType(Text, *Value.Array.ElementValueInfo);
            else
                Text.Append(Value.Array.ElementType
                    ? Value.Array.ElementType->Name.CStr()
                    : (Value.Array.ElementTypeName ? Value.Array.ElementTypeName : "<unresolved>"));
            break;
        case EPropertyValueKind::Map:
            Text.Append("map<");
            if (Value.Map.KeyValueInfo)
                AppendPropertyValueType(Text, *Value.Map.KeyValueInfo);
            else
                Text.Append(Value.Map.KeyType
                    ? Value.Map.KeyType->Name.CStr()
                    : (Value.Map.KeyTypeName ? Value.Map.KeyTypeName : "<unresolved>"));
            Text.Append(", ");
            if (Value.Map.MappedValueInfo)
                AppendPropertyValueType(Text, *Value.Map.MappedValueInfo);
            else
                Text.Append(Value.Map.ValueType
                    ? Value.Map.ValueType->Name.CStr()
                    : (Value.Map.ValueTypeName ? Value.Map.ValueTypeName : "<unresolved>"));
            Text.Append(">");
            break;
        case EPropertyValueKind::Value:
        default:
            Text.Append(Value.Type
                ? Value.Type->Name.CStr()
                : (Value.TypeName ? Value.TypeName : "<unresolved>"));
            break;
        }
    }

    // '[const ]<Type>[*|&|&&]', the way the parameter or result is declared.
    FString SpellType(const char* Name, bool bConst, bool bPointer, bool bPointerConst, bool bReference, bool bRValueReference)
    {
        FString Text;
        if (bConst)
        {
            Text.Append("const ");
        }
        Text.Append(Name);
        if (bPointer)
        {
            Text.Append("*");
            if (bPointerConst)
            {
                Text.Append(" const");
            }
        }
        if (bRValueReference)
        {
            Text.Append("&&");
        }
        else if (bReference)
        {
            Text.Append("&");
        }
        return Text;
    }

    // Counts the parameter and return types that are named but not registered, the same rule
    // FReflectionRegistry::CountUnresolvedFunctionTypes() applies. A void result and a void
    // pointee have no name, so they never count.
    std::size_t CountUnresolved(const FFunctionInfo& Function)
    {
        std::size_t Count = 0;
        if (!Function.ReturnType && Function.ReturnTypeName)
        {
            ++Count;
        }
        for (const FParameterInfo& Parameter : Function.Parameters)
        {
            if (!Parameter.Type && Parameter.TypeName)
            {
                ++Count;
            }
        }
        return Count;
    }
}

namespace ReflectionInspection
{
    Reflection_API FString Describe(const FTypeInfoHandle& TypeHandle)
    {
        if (!TypeHandle)
            return FString("<unavailable reflected type>");
        const FTypeInfo& Type = *TypeHandle;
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

        if (Type.Kind == ETypeKind::Enum)
        {
            Text.Append(" underlying ");
            Text.Append(Type.EnumUnderlyingTypeName ? Type.EnumUnderlyingTypeName : "<unresolved>");
            Text.Append(" (");
            Text.Append(NumberToString(Type.EnumUnderlyingSize));
            Text.Append(" bytes, ");
            Text.Append(Type.bEnumUnderlyingSigned ? "signed" : "unsigned");
            Text.Append(")");
        }

        for (const FPropertyInfo& Property : Type.Properties)
        {
            Text.Append("\n  property ");
            Text.Append(Property.Name.CStr());
            Text.Append(" -> ");

            if (Property.Reference != EPropertyReference::None)
            {
                // A reference has no declared member type to print; the referent's type is a
                // property of the value at run time.
                Text.Append("engine object");
            }
            else if (Property.Array.IsArray())
            {
                Text.Append("array of ");
                if (Property.Array.ElementValueInfo)
                    AppendPropertyValueType(Text, *Property.Array.ElementValueInfo);
                else
                    Text.Append(Property.Array.ElementType
                        ? Property.Array.ElementType->Name.CStr()
                        : (Property.Array.ElementTypeName ? Property.Array.ElementTypeName : "<unresolved>"));
            }
            else if (Property.Map.IsMap())
            {
                Text.Append("map<");
                if (Property.Map.KeyValueInfo)
                    AppendPropertyValueType(Text, *Property.Map.KeyValueInfo);
                else
                    Text.Append(Property.Map.KeyType
                        ? Property.Map.KeyType->Name.CStr()
                        : (Property.Map.KeyTypeName ? Property.Map.KeyTypeName : "<unresolved>"));
                Text.Append(", ");
                if (Property.Map.MappedValueInfo)
                    AppendPropertyValueType(Text, *Property.Map.MappedValueInfo);
                else
                    Text.Append(Property.Map.ValueType
                        ? Property.Map.ValueType->Name.CStr()
                        : (Property.Map.ValueTypeName ? Property.Map.ValueTypeName : "<unresolved>"));
                Text.Append(">");
            }
            else
            {
                Text.Append("type ");
                Text.Append(Property.Type ? Property.Type->Name.CStr() : (Property.TypeName ? Property.TypeName : "<unresolved>"));
                Text.Append(" (");
                Text.Append(Property.Type ? KindName(Property.Type->Kind) : "<unresolved>");
                Text.Append(")");
            }

            Text.Append(" read-only ");
            Text.Append(Property.IsReadOnly() ? "true" : "false");
        }

        for (const FFunctionInfo& Function : Type.Functions)
        {
            Text.Append("\n  function ");
            Text.Append(Function.Name.CStr());
            Text.Append("(");

            for (int32_t Index = 0; Index < Function.Parameters.Num(); ++Index)
            {
                const FParameterInfo& Parameter = Function.Parameters[Index];
                if (Index > 0)
                {
                    Text.Append(", ");
                }

                Text.Append(SpellType(
                    ValueTypeName(Parameter.Type, Parameter.TypeName),
                    Parameter.bIsConst,
                    Parameter.bIsPointer,
                    Parameter.bIsPointerConst,
                    Parameter.bIsReference,
                    Parameter.bIsRValueReference).CStr());

                if (!Parameter.Name.IsEmpty())
                {
                    Text.Append(" ");
                    Text.Append(Parameter.Name.CStr());
                }
            }

            Text.Append(")");
            if (Function.bIsConst)
            {
                Text.Append(" const");
            }

            Text.Append(" -> ");
            if (Function.bReturnsVoid)
            {
                Text.Append("void");
            }
            else
            {
                Text.Append(SpellType(
                    ValueTypeName(Function.ReturnType, Function.ReturnTypeName),
                    Function.bReturnsConst,
                    Function.bReturnsPointer,
                    false,
                    Function.bReturnsReference,
                    Function.bReturnsRValueReference).CStr());
            }

            Text.Append(" invokable ");
            Text.Append(Function.IsInvokable() ? "true" : "false");
            if (!Function.IsInvokable() && Function.NonInvokableReason)
            {
                Text.Append(" (");
                Text.Append(Function.NonInvokableReason);
                Text.Append(")");
            }

            const std::size_t Unresolved = CountUnresolved(Function);
            if (Unresolved > 0)
            {
                Text.Append(" unresolved ");
                Text.Append(NumberToString(Unresolved).CStr());
            }
        }

        return Text;
    }
}
