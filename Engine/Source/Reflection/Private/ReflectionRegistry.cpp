#include "ReflectionRegistry.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Logging/Log.h"
#include "Modules/ModuleInterface.h"
#include <cstring>
#include <utility>
#include <thread>
#include <mutex>
#include <cstdlib>
#include <limits>

namespace
{
    // Registry access is serialized on the startup/game thread. Scoped metadata handles
    // pin module code, while this contract protects table mutation and internal pointers.
    // Fail immediately on an accidental worker-thread registry call.
    void CheckReflectionRegistryThread(const char* Operation)
    {
        static std::mutex BindingMutex;
        static std::thread::id OwnerThread;
        const std::thread::id CurrentThread = std::this_thread::get_id();
        {
            std::lock_guard<std::mutex> Lock(BindingMutex);
            if (OwnerThread == std::thread::id{})
                OwnerThread = CurrentThread;
        }
        if (OwnerThread != CurrentThread)
        {
            TELOS_LOG(LogCore, Fatal,
                "[ReflectionRegistry] Thread violation: '{}' must run on the registry owner thread.",
                Operation);
            std::abort();
        }
    }

    // The built-in descriptors are instantiated in this module, so their operation pointers
    // belong to this module's library and this module must release them before it is freed.
    // The module name comes from the build definition rather than a literal so a renamed
    // module folder does not silently leave orphaned metadata behind.
    constexpr const char* BuiltinModuleName = TELOS_CURRENT_MODULE_NAME;

    // ==========================================================================
    // Process-wide storage
    //
    // Kept in this translation unit so the public header stays a pure
    // declaration and the table never crosses the module boundary. TMap is an
    // unordered_map underneath: it is node based, so a pointer to a value stays
    // valid when other types are inserted or erased. That is what makes
    // FPropertyInfo::Type and registry-internal pointers safe to hold until the type
    // it points at is unregistered.
    // ==========================================================================
    struct FReflectionStorage
    {
        TMap<FString, FTypeInfo> Types;
        // One default virtual package per module for the initial contribution model.
        // This is a namespace mapping, not an ownership or lifetime relationship.
        TMap<FString, FString> ModulePackages;
        // Path lookup stores the internal key rather than a descriptor pointer, avoiding
        // a second pointer-lifetime invariant.
        TMap<FString, FString> TypesByPath;
    };

    FReflectionStorage& Storage()
    {
        static FReflectionStorage Instance;
        return Instance;
    }

    // Example: package /Game/Game + C++ type Game::Characters::Player
    // -> /Game/Game.Game.Characters.Player.
    // Reserved path-segment characters in module names are percent-encoded so a module
    // such as Telos.Bootstrap cannot collide with module Telos + namespace Bootstrap.
    // Source-file location is deliberately not part of reflected type identity.
    FString MakeReflectedTypePath(
        const FString& PackagePath,
        const FString& ModuleName,
        const FString& TypeName)
    {
        FString Path;
        if (!PackagePath.IsEmpty())
        {
            Path = PackagePath;
        }
        else
        {
            // Compatibility for modules that have not yet declared a package
            // contribution. New engine modules should always provide PackagePath.
            Path = FString("/Script/");
            const char* ModuleCursor = ModuleName.CStr();
            while (*ModuleCursor)
            {
                switch (*ModuleCursor)
                {
                case '%': Path.Append("%25"); break;
                case '.': Path.Append("%2E"); break;
                case '/': Path.Append("%2F"); break;
                case '\\': Path.Append("%5C"); break;
                default:
                {
                    const char Character[2] = { *ModuleCursor, '\0' };
                    Path.Append(Character);
                    break;
                }
                }
                ++ModuleCursor;
            }
        }

        Path.Append(".");
        const char* Cursor = TypeName.CStr();
        while (*Cursor)
        {
            if (Cursor[0] == ':' && Cursor[1] == ':')
            {
                Path.Append(".");
                Cursor += 2;
                continue;
            }

            const char Character[2] = { *Cursor, '\0' };
            Path.Append(Character);
            ++Cursor;
        }
        return Path;
    }

    bool IsSupportedEnumUnderlyingType(const char* TypeName)
    {
        if (!TypeName)
            return false;
#define IS_ENUM_UNDERLYING(T) (std::strcmp(TypeName, QualifiedTypeName<T>()) == 0)
        return IS_ENUM_UNDERLYING(char) ||
               IS_ENUM_UNDERLYING(signed char) ||
               IS_ENUM_UNDERLYING(unsigned char) ||
               IS_ENUM_UNDERLYING(wchar_t) ||
               IS_ENUM_UNDERLYING(char8_t) ||
               IS_ENUM_UNDERLYING(char16_t) ||
               IS_ENUM_UNDERLYING(char32_t) ||
               IS_ENUM_UNDERLYING(short) ||
               IS_ENUM_UNDERLYING(unsigned short) ||
               IS_ENUM_UNDERLYING(int) ||
               IS_ENUM_UNDERLYING(unsigned int) ||
               IS_ENUM_UNDERLYING(long) ||
               IS_ENUM_UNDERLYING(unsigned long) ||
               IS_ENUM_UNDERLYING(long long) ||
               IS_ENUM_UNDERLYING(unsigned long long);
#undef IS_ENUM_UNDERLYING
    }

    const char* DescribeKind(ETypeKind Kind)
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
    
    const char* DescribeReference(EPropertyReference Reference)
    {
        switch (Reference)
        {
        case EPropertyReference::None:
            return "a value";
        case EPropertyReference::EngineObject:
            return "an engine reference";
        }
        return "unknown";
    }

    bool IsResolvedTypeConsistent(const char* TypeName, const FTypeInfo* Type)
    {
        if (!Type) return true;

        // Do not dereference an arbitrary caller-supplied pointer. First establish that it
        // is one of this registry's live descriptors, then compare its stable key/name.
        for (const auto& Pair : Storage().Types)
        {
            if (&Pair.second == Type)
            {
                return !TypeName || std::strcmp(Pair.first.CStr(), TypeName) == 0;
            }
        }
        return false;
    }

    // Every invariant a function descriptor must satisfy before it enters the table. The
    // template-generated descriptors are consistent by construction, but RegisterType(FTypeInfo)
    // is a public entry point and must not trust its caller. The checks mirror the flags the
    // invoker and the inspector read; a descriptor that fails one is a defect, not data.
    bool ValidateFunction(const FFunctionInfo& Function, const FString& TypeName)
    {
        const char* FunctionName = Function.Name.CStr();

        if (Function.Name.IsEmpty())
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': a function has no name.",
                TypeName.CStr()
            );
            return false;
        }

        if (Function.bReturnsVoid)
        {
            if (Function.ReturnTypeName || Function.ReturnType ||
                Function.bReturnsConst || Function.bReturnsReference ||
                Function.bReturnsRValueReference || Function.bReturnsPointer)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': function '{}' is marked void but "
                    "describes a return type or return qualifiers.",
                    TypeName.CStr(),
                    FunctionName
                );
                return false;
            }
        }
        else
        {
            if (Function.bReturnsPointer && Function.bReturnsReference)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': function '{}' returns both a pointer "
                    "and a reference.",
                    TypeName.CStr(),
                    FunctionName
                );
                return false;
            }

            if (Function.bReturnsRValueReference && !Function.bReturnsReference)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': function '{}' has an rvalue-reference "
                    "return flag without a reference flag.",
                    TypeName.CStr(),
                    FunctionName
                );
                return false;
            }

            // A pointer to void has no value type identity and no resolved type; every other
            // non-void return must carry one or the other.
            const bool bVoidPointee =
                Function.bReturnsPointer && !Function.ReturnTypeName && !Function.ReturnType;
            if (!Function.ReturnTypeName && !Function.ReturnType && !bVoidPointee)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': function '{}' has a non-void return "
                    "with no return type identity.",
                    TypeName.CStr(),
                    FunctionName
                );
                return false;
            }
        }

        if (!IsResolvedTypeConsistent(Function.ReturnTypeName, Function.ReturnType))
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Refusing to register '{}': function '{}' has a return type pointer that does not resolve to its declared type name.",
                TypeName.CStr(), FunctionName);
            return false;
        }

        if (Function.Invoke && Function.NonInvokableReason)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': function '{}' has an invoker and also "
                "reports why it is not invokable.",
                TypeName.CStr(),
                FunctionName
            );
            return false;
        }

        if (Function.Invoke && Function.bReturnsRValueReference)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': function '{}' has an invoker but returns "
                "an rvalue reference.",
                TypeName.CStr(),
                FunctionName
            );
            return false;
        }

        for (int32_t ParameterIndex = 0; ParameterIndex < Function.Parameters.Num(); ++ParameterIndex)
        {
            const FParameterInfo& Parameter = Function.Parameters[ParameterIndex];

            if (Parameter.bIsPointerConst && (!Parameter.bIsPointer || !Parameter.bIsReference))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Refusing to register '{}': parameter {} of function '{}' has top-level pointer constness without being a pointer reference.",
                    TypeName.CStr(), ParameterIndex, FunctionName);
                return false;
            }

            if (Parameter.bIsRValueReference && !Parameter.bIsReference)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': parameter {} of function '{}' has an "
                    "rvalue-reference flag without a reference flag.",
                    TypeName.CStr(),
                    ParameterIndex,
                    FunctionName
                );
                return false;
            }

            if (!IsResolvedTypeConsistent(Parameter.TypeName, Parameter.Type))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Refusing to register '{}': parameter {} of function '{}' has a type pointer that does not resolve to its declared type name.",
                    TypeName.CStr(), ParameterIndex, FunctionName);
                return false;
            }

            // Same void-pointee exception as the return type: a void* parameter has no value
            // type to name, while a pointer to an unregistered type still carries TypeName.
            const bool bVoidPointee =
                Parameter.bIsPointer && !Parameter.TypeName && !Parameter.Type;
            if (!Parameter.TypeName && !Parameter.Type && !bVoidPointee)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': parameter {} of function '{}' carries "
                    "no type identity.",
                    TypeName.CStr(),
                    ParameterIndex,
                    FunctionName
                );
                return false;
            }

            if (Function.Invoke && Parameter.bIsRValueReference)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': function '{}' has an invoker but "
                    "parameter {} is an rvalue reference.",
                    TypeName.CStr(),
                    FunctionName,
                    ParameterIndex
                );
                return false;
            }

            if (!Parameter.Name.IsEmpty())
            {
                for (int32_t OtherIndex = 0; OtherIndex < ParameterIndex; ++OtherIndex)
                {
                    if (Function.Parameters[OtherIndex].Name == Parameter.Name)
                    {
                        TELOS_LOG(
                            LogCore,
                            Error,
                            "[ReflectionRegistry] Refusing to register '{}': parameters {} and {} of function "
                            "'{}' share the name '{}'.",
                            TypeName.CStr(),
                            OtherIndex,
                            ParameterIndex,
                            FunctionName,
                            Parameter.Name.CStr()
                        );
                        return false;
                    }
                }
            }
        }

        return true;
    }

    bool OptionalTextEquals(const char* A, const char* B)
    {
        if (!A || !*A) return !B || !*B;
        return B && std::strcmp(A, B) == 0;
    }

    bool SameValueShape(const FPropertyValueInfo* A, const FPropertyValueInfo* B)
    {
        if (!A || !B)
            return A == B;
        if (A->Kind != B->Kind || !OptionalTextEquals(A->TypeName, B->TypeName) ||
            ((A->ResolveReference != nullptr) != (B->ResolveReference != nullptr)) ||
            ((A->AssignReference != nullptr) != (B->AssignReference != nullptr)))
            return false;

        if (A->Kind == EPropertyValueKind::Array)
        {
            const FArrayPropertyInfo& Left = A->Array;
            const FArrayPropertyInfo& Right = B->Array;
            return OptionalTextEquals(Left.ElementTypeName, Right.ElementTypeName) &&
                ((Left.Num != nullptr) == (Right.Num != nullptr)) &&
                ((Left.GetConst != nullptr) == (Right.GetConst != nullptr)) &&
                ((Left.GetMutable != nullptr) == (Right.GetMutable != nullptr)) &&
                ((Left.Clear != nullptr) == (Right.Clear != nullptr)) &&
                ((Left.AddDefault != nullptr) == (Right.AddDefault != nullptr)) &&
                Left.bElementsAreReferences == Right.bElementsAreReferences &&
                ((Left.ResolveReference != nullptr) == (Right.ResolveReference != nullptr)) &&
                ((Left.AssignReference != nullptr) == (Right.AssignReference != nullptr)) &&
                SameValueShape(Left.ElementValueInfo, Right.ElementValueInfo);
        }
        if (A->Kind == EPropertyValueKind::Map)
        {
            const FMapPropertyInfo& Left = A->Map;
            const FMapPropertyInfo& Right = B->Map;
            return OptionalTextEquals(Left.KeyTypeName, Right.KeyTypeName) &&
                OptionalTextEquals(Left.ValueTypeName, Right.ValueTypeName) &&
                ((Left.Num != nullptr) == (Right.Num != nullptr)) &&
                ((Left.ForEach != nullptr) == (Right.ForEach != nullptr)) &&
                ((Left.Clear != nullptr) == (Right.Clear != nullptr)) &&
                ((Left.Contains != nullptr) == (Right.Contains != nullptr)) &&
                ((Left.FindOrAdd != nullptr) == (Right.FindOrAdd != nullptr)) &&
                ((Left.CreateKey != nullptr) == (Right.CreateKey != nullptr)) &&
                ((Left.DestroyKey != nullptr) == (Right.DestroyKey != nullptr)) &&
                Left.bCanCreateKey == Right.bCanCreateKey &&
                Left.bCanDefaultConstructValue == Right.bCanDefaultConstructValue &&
                Left.bKeysAreReferences == Right.bKeysAreReferences &&
                Left.bValuesAreReferences == Right.bValuesAreReferences &&
                ((Left.ResolveKeyReference != nullptr) == (Right.ResolveKeyReference != nullptr)) &&
                ((Left.ResolveValueReference != nullptr) == (Right.ResolveValueReference != nullptr)) &&
                ((Left.AssignValueReference != nullptr) == (Right.AssignValueReference != nullptr)) &&
                SameValueShape(Left.KeyValueInfo, Right.KeyValueInfo) &&
                SameValueShape(Left.MappedValueInfo, Right.MappedValueInfo);
        }
        return true;
    }

    const char* OperationState(bool bPresent)
    {
        return bPresent ? "present" : "absent";
    }

    // Two registrations of one type must agree on which operations the type supports. The
    // function pointers themselves differ between modules (each instantiates its own copy), so
    // only presence is compared, exactly as with the invoker pointers on functions.
    bool OperationsAgree(const FTypeInfo& Existing, const FTypeInfo& Incoming)
    {
        const bool bSameConstruct =
            (Existing.Operations.Construct != nullptr) == (Incoming.Operations.Construct != nullptr);
        const bool bSameDestruct =
            (Existing.Operations.Destruct != nullptr) == (Incoming.Operations.Destruct != nullptr);
        const bool bSameCopy =
            (Existing.Operations.Copy != nullptr) == (Incoming.Operations.Copy != nullptr);
        const bool bSameIdentical =
            (Existing.Operations.Identical != nullptr) == (Incoming.Operations.Identical != nullptr);

        if (bSameConstruct && bSameDestruct && bSameCopy && bSameIdentical)
        {
            return true;
        }

        TELOS_LOG(
            LogCore,
            Error,
            "[ReflectionRegistry] Operation capability mismatch for '{}': '{}' reports Construct={}, "
            "Destruct={}, Copy={}, Identical={}; '{}' reports Construct={}, Destruct={}, Copy={}, Identical={}. "
            "Rebuild every module against the same headers.",
            Existing.Name.CStr(),
            Existing.OwningModule.CStr(),
            OperationState(Existing.Operations.Construct != nullptr),
            OperationState(Existing.Operations.Destruct != nullptr),
            OperationState(Existing.Operations.Copy != nullptr),
            OperationState(Existing.Operations.Identical != nullptr),
            Incoming.OwningModule.CStr(),
            OperationState(Incoming.Operations.Construct != nullptr),
            OperationState(Incoming.Operations.Destruct != nullptr),
            OperationState(Incoming.Operations.Copy != nullptr),
            OperationState(Incoming.Operations.Identical != nullptr)
        );
        return false;
    }


    // The identity a property uses to name its member type. A descriptor built from
    // TMemberProperty always carries TypeName; a hand-built one may instead point Type
    // at metadata directly. Both spell the same thing, so compare the resolved name
    // when there is no interned identity.
    const char* TypeIdentity(const FPropertyInfo& Property)
    {
        if (Property.TypeName)
        {
            return Property.TypeName;
        }
        return Property.Type ? Property.Type->Name.CStr() : "";
    }

    bool ValueRefersTo(const FPropertyValueInfo* Value, const FTypeInfo& Type)
    {
        if (!Value)
            return false;
        if (Value->Type == &Type ||
            (Value->Kind == EPropertyValueKind::Value && Value->TypeName &&
             std::strcmp(Value->TypeName, Type.Name.CStr()) == 0))
            return true;
        if (Value->Kind == EPropertyValueKind::Array)
        {
            const FArrayPropertyInfo& Array = Value->Array;
            return Array.ElementType == &Type ||
                (Array.ElementTypeName && std::strcmp(Array.ElementTypeName, Type.Name.CStr()) == 0) ||
                ValueRefersTo(Array.ElementValueInfo, Type);
        }
        if (Value->Kind == EPropertyValueKind::Map)
        {
            const FMapPropertyInfo& Map = Value->Map;
            return Map.KeyType == &Type || Map.ValueType == &Type ||
                ValueRefersTo(Map.KeyValueInfo, Type) ||
                ValueRefersTo(Map.MappedValueInfo, Type);
        }
        return false;
    }

    bool PropertyRefersTo(const FPropertyInfo& Property, const FTypeInfo& Type)
    {
        if (Property.Type == &Type || Property.Array.ElementType == &Type ||
            Property.Map.KeyType == &Type || Property.Map.ValueType == &Type)
            return true;
        if (Property.TypeName && std::strcmp(Property.TypeName, Type.Name.CStr()) == 0)
            return true;
        if (Property.Array.ElementTypeName &&
            std::strcmp(Property.Array.ElementTypeName, Type.Name.CStr()) == 0)
            return true;
        if ((Property.Map.KeyTypeName && std::strcmp(Property.Map.KeyTypeName, Type.Name.CStr()) == 0) ||
            (Property.Map.ValueTypeName && std::strcmp(Property.Map.ValueTypeName, Type.Name.CStr()) == 0))
            return true;
        return ValueRefersTo(Property.Array.ElementValueInfo, Type) ||
               ValueRefersTo(Property.Map.KeyValueInfo, Type) ||
               ValueRefersTo(Property.Map.MappedValueInfo, Type);
    }
    
     const char* ParameterIdentity(const FParameterInfo& Parameter)
    {
        if (Parameter.TypeName)
        {
            return Parameter.TypeName;
        }
        return Parameter.Type ? Parameter.Type->Name.CStr() : "";
    }

    const char* FunctionReturnIdentity(const FFunctionInfo& Function)
    {
        if (Function.ReturnTypeName)
        {
            return Function.ReturnTypeName;
        }
        return Function.ReturnType ? Function.ReturnType->Name.CStr() : "";
    }

    // What a registered type refers to, so unregistration can refuse before erasing a
    // type another descriptor still points at. Properties and both halves of a function
    // signature hold FTypeInfo* exactly the same way.
    struct FTypeReference
    {
        const char* Kind = nullptr;
        const char* Name = nullptr;
        const char* Detail = nullptr;
    };

    bool FindTypeReference(const FTypeInfo& Referrer, const FTypeInfo& Candidate, FTypeReference& OutReference)
    {
        for (const FPropertyInfo& Property : Referrer.Properties)
        {
            if (PropertyRefersTo(Property, Candidate))
            {
                OutReference = { "property", Property.Name.CStr(), nullptr };
                return true;
            }
        }

        for (const FFunctionInfo& Function : Referrer.Functions)
        {
            if (Function.ReturnType == &Candidate ||
                (Function.ReturnTypeName &&
                 std::strcmp(Function.ReturnTypeName, Candidate.Name.CStr()) == 0))
            {
                OutReference = { "return type of function", Function.Name.CStr(), nullptr };
                return true;
            }

            for (const FParameterInfo& Parameter : Function.Parameters)
            {
                if (Parameter.Type == &Candidate ||
                    (Parameter.TypeName &&
                     std::strcmp(Parameter.TypeName, Candidate.Name.CStr()) == 0))
                {
                    OutReference = {
                        "parameter type of function",
                        Function.Name.CStr(),
                        Parameter.Name.IsEmpty() ? nullptr : Parameter.Name.CStr()
                    };
                    return true;
                }
            }
        }

        return false;
    }

    bool MetadataAgree(const FMetadata& Existing, const FMetadata& Incoming)
    {
        if (Existing.Num() != Incoming.Num())
            return false;
        for (int32_t Index = 0; Index < Existing.Num(); ++Index)
        {
            const FMetadataEntry& Left = Existing.Entries[Index];
            const FMetadataEntry& Right = Incoming.Entries[Index];
            if (Left.Name != Right.Name || Left.Value != Right.Value)
                return false;
        }
        return true;
    }

    // Function descriptors agree only when they describe the same signature. The invoke
    // pointer is not compared: every module instantiates its own copy of the same template.
    bool FunctionsAgree(const FTypeInfo& Existing, const FTypeInfo& Incoming)
    {
        const char* Name = Existing.Name.CStr();

        if (Existing.Functions.Num() != Incoming.Functions.Num())
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Function count mismatch for '{}': '{}' registered {}, '{}' registered {}. "
                "Rebuild every module against the same headers.",
                Name,
                Existing.OwningModule.CStr(),
                Existing.Functions.Num(),
                Incoming.OwningModule.CStr(),
                Incoming.Functions.Num()
            );
            return false;
        }

        for (int32_t Index = 0; Index < Existing.Functions.Num(); ++Index)
        {
            const FFunctionInfo& Registered = Existing.Functions[Index];
            const FFunctionInfo& Candidate = Incoming.Functions[Index];

            if (Registered.Name != Candidate.Name)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Function mismatch for '{}' at index {}: '{}' registered '{}', '{}' registered '{}'. "
                    "Function order is part of the descriptor. Rebuild every module against the same headers.",
                    Name,
                    Index,
                    Existing.OwningModule.CStr(),
                    Registered.Name.CStr(),
                    Incoming.OwningModule.CStr(),
                    Candidate.Name.CStr()
                );
                return false;
            }

            if (!MetadataAgree(Registered.Metadata, Candidate.Metadata))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Function '{}' of '{}' has different reflected metadata between '{}' and '{}'. Rebuild every module against the same headers.",
                    Registered.Name.CStr(), Name, Existing.OwningModule.CStr(), Incoming.OwningModule.CStr());
                return false;
            }

            if (Registered.SourceOwnerName != Candidate.SourceOwnerName ||
                Registered.SourceFunctionName != Candidate.SourceFunctionName ||
                Registered.SourceSignature != Candidate.SourceSignature ||
                !OptionalTextEquals(Registered.NonInvokableReason, Candidate.NonInvokableReason))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Function '{}' of '{}' has different source/code-generation metadata between '{}' and '{}'. Rebuild every module against the same headers.",
                    Registered.Name.CStr(), Name, Existing.OwningModule.CStr(), Incoming.OwningModule.CStr());
                return false;
            }

            if (Registered.bIsConst != Candidate.bIsConst ||
                Registered.bReturnsVoid != Candidate.bReturnsVoid ||
                Registered.bReturnsConst != Candidate.bReturnsConst ||
                Registered.bReturnsReference != Candidate.bReturnsReference ||
                Registered.bReturnsRValueReference != Candidate.bReturnsRValueReference ||
                Registered.bReturnsPointer != Candidate.bReturnsPointer)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Function '{}' of '{}' does not have the same qualifiers according to '{}' and '{}'. "
                    "Rebuild every module against the same headers.",
                    Registered.Name.CStr(),
                    Name,
                    Existing.OwningModule.CStr(),
                    Incoming.OwningModule.CStr()
                );
                return false;
            }

            // Invokability is a capability derived from the signature. One module supporting a
            // signature while another describes it but cannot call it is an ODR-level difference
            // in what the reflected type promises, even though the descriptor text matches.
            if (Registered.IsInvokable() != Candidate.IsInvokable())
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Function '{}' of '{}' is {} according to '{}' but {} according to '{}'. "
                    "Rebuild every module against the same headers.",
                    Registered.Name.CStr(),
                    Name,
                    Registered.IsInvokable() ? "invokable" : "not invokable",
                    Existing.OwningModule.CStr(),
                    Candidate.IsInvokable() ? "invokable" : "not invokable",
                    Incoming.OwningModule.CStr()
                );
                return false;
            }

            if (std::strcmp(FunctionReturnIdentity(Registered), FunctionReturnIdentity(Candidate)) != 0)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Function '{}' of '{}' has return type '{}' according to '{}', but '{}' according to '{}'. "
                    "Rebuild every module against the same headers.",
                    Registered.Name.CStr(),
                    Name,
                    FunctionReturnIdentity(Registered),
                    Existing.OwningModule.CStr(),
                    FunctionReturnIdentity(Candidate),
                    Incoming.OwningModule.CStr()
                );
                return false;
            }

            if (Registered.Parameters.Num() != Candidate.Parameters.Num())
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Function '{}' of '{}' has {} parameter(s) according to '{}' and {} according to '{}'. "
                    "Rebuild every module against the same headers.",
                    Registered.Name.CStr(),
                    Name,
                    Registered.Parameters.Num(),
                    Existing.OwningModule.CStr(),
                    Candidate.Parameters.Num(),
                    Incoming.OwningModule.CStr()
                );
                return false;
            }

            for (int32_t ParameterIndex = 0; ParameterIndex < Registered.Parameters.Num(); ++ParameterIndex)
            {
                const FParameterInfo& RegisteredParameter = Registered.Parameters[ParameterIndex];
                const FParameterInfo& CandidateParameter = Candidate.Parameters[ParameterIndex];

                if (RegisteredParameter.Name != CandidateParameter.Name ||
                    RegisteredParameter.bIsConst != CandidateParameter.bIsConst ||
                    RegisteredParameter.bIsReference != CandidateParameter.bIsReference ||
                    RegisteredParameter.bIsRValueReference != CandidateParameter.bIsRValueReference ||
                    RegisteredParameter.bIsPointer != CandidateParameter.bIsPointer ||
                    RegisteredParameter.bIsPointerConst != CandidateParameter.bIsPointerConst ||
                    std::strcmp(ParameterIdentity(RegisteredParameter), ParameterIdentity(CandidateParameter)) != 0)
                {
                    TELOS_LOG(
                        LogCore,
                        Error,
                        "[ReflectionRegistry] Parameter {} of function '{}' of '{}' differs between '{}' and '{}'. "
                        "Rebuild every module against the same headers.",
                        ParameterIndex,
                        Registered.Name.CStr(),
                        Name,
                        Existing.OwningModule.CStr(),
                        Incoming.OwningModule.CStr()
                    );
                    return false;
                }
            }
        }

        return true;
    }


    // Two registrations of one name describe the same type only when they agree on
    // everything a consumer can observe without running code. Function pointers are
    // deliberately not compared: every module instantiates its own copy of the same
    // template, so the addresses differ even when the code is identical. The first
    // registration's pointers are kept.
    bool DescriptorsAgree(const FTypeInfo& Existing, const FTypeInfo& Incoming)
    {
        const char* Name = Existing.Name.CStr();

        if (Existing.SourceTypeName != Incoming.SourceTypeName)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Source type token mismatch for '{}': '{}' recorded '{}', '{}' recorded '{}'. Rebuild every module against the same headers.",
                Name, Existing.OwningModule.CStr(), Existing.SourceTypeName.CStr(),
                Incoming.OwningModule.CStr(), Incoming.SourceTypeName.CStr());
            return false;
        }

        if (Existing.OwningModule == Incoming.OwningModule &&
            (Existing.PackagePath != Incoming.PackagePath ||
             Existing.PathModuleName != Incoming.PathModuleName))
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Path identity mismatch for '{}': '{}' registered package/module '{}', '{}' registered package/module '{}'. Rebuild every module against the same package contribution.",
                Name,
                Existing.OwningModule.CStr(),
                Existing.PackagePath.IsEmpty() ? Existing.PathModuleName.CStr() : Existing.PackagePath.CStr(),
                Incoming.OwningModule.CStr(),
                Incoming.PackagePath.IsEmpty() ? Incoming.PathModuleName.CStr() : Incoming.PackagePath.CStr());
            return false;
        }

        if (!MetadataAgree(Existing.Metadata, Incoming.Metadata))
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Type '{}' has different reflected metadata according to '{}' and '{}'. Rebuild every module against the same headers.",
                Name, Existing.OwningModule.CStr(), Incoming.OwningModule.CStr());
            return false;
        }

        if (Existing.Kind != Incoming.Kind)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Kind mismatch for '{}': '{}' registered it as {}, '{}' as {}. "
                "Rebuild every module against the same headers.",
                Name,
                Existing.OwningModule.CStr(),
                DescribeKind(Existing.Kind),
                Incoming.OwningModule.CStr(),
                DescribeKind(Incoming.Kind)
            );
            return false;
        }

        const bool bSameUnderlyingName =
            (!Existing.EnumUnderlyingTypeName && !Incoming.EnumUnderlyingTypeName) ||
            (Existing.EnumUnderlyingTypeName && Incoming.EnumUnderlyingTypeName &&
             std::strcmp(Existing.EnumUnderlyingTypeName, Incoming.EnumUnderlyingTypeName) == 0);
        if (!bSameUnderlyingName ||
            Existing.EnumUnderlyingSize != Incoming.EnumUnderlyingSize ||
            Existing.bEnumUnderlyingSigned != Incoming.bEnumUnderlyingSigned)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Enum underlying-type metadata mismatch for '{}': '{}' registered '{}' ({} bytes, {}), '{}' registered '{}' ({} bytes, {}). Rebuild every module against the same headers.",
                Name, Existing.OwningModule.CStr(),
                Existing.EnumUnderlyingTypeName ? Existing.EnumUnderlyingTypeName : "<none>",
                Existing.EnumUnderlyingSize, Existing.bEnumUnderlyingSigned ? "signed" : "unsigned",
                Incoming.OwningModule.CStr(),
                Incoming.EnumUnderlyingTypeName ? Incoming.EnumUnderlyingTypeName : "<none>",
                Incoming.EnumUnderlyingSize, Incoming.bEnumUnderlyingSigned ? "signed" : "unsigned");
            return false;
        }

        if (Existing.Size != Incoming.Size || Existing.Alignment != Incoming.Alignment)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Layout mismatch for '{}': '{}' registered sizeof={} align={}, "
                "'{}' compiled sizeof={} align={}. Rebuild every module against the same headers.",
                Name,
                Existing.OwningModule.CStr(),
                Existing.Size,
                Existing.Alignment,
                Incoming.OwningModule.CStr(),
                Incoming.Size,
                Incoming.Alignment
            );
            return false;
        }

        if (!OperationsAgree(Existing, Incoming))
        {
            return false;
        }
        if (Existing.EnumValues.Num() != Incoming.EnumValues.Num())
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Enumerator count mismatch for '{}': '{}' registered {}, '{}' registered {}.",
                Name, Existing.OwningModule.CStr(), Existing.EnumValues.Num(),
                Incoming.OwningModule.CStr(), Incoming.EnumValues.Num());
            return false;
        }
        for (int32_t Index = 0; Index < Existing.EnumValues.Num(); ++Index)
        {
            const FEnumValueInfo& A = Existing.EnumValues[Index];
            const FEnumValueInfo& B = Incoming.EnumValues[Index];
            if (A.Name != B.Name || A.ValueBits != B.ValueBits ||
                A.SignedValue != B.SignedValue || A.bIsSigned != B.bIsSigned ||
                !MetadataAgree(A.Metadata, B.Metadata))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Enumerator mismatch for '{}' at index {} between '{}' and '{}'.",
                    Name, Index, Existing.OwningModule.CStr(), Incoming.OwningModule.CStr());
                return false;
            }
        }


        if (Existing.Properties.Num() != Incoming.Properties.Num())
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Property count mismatch for '{}': '{}' registered {}, '{}' registered {}. "
                "Rebuild every module against the same headers.",
                Name,
                Existing.OwningModule.CStr(),
                Existing.Properties.Num(),
                Incoming.OwningModule.CStr(),
                Incoming.Properties.Num()
            );
            return false;
        }

        for (int32_t Index = 0; Index < Existing.Properties.Num(); ++Index)
        {
            const FPropertyInfo& Registered = Existing.Properties[Index];
            const FPropertyInfo& Candidate = Incoming.Properties[Index];

            if (Registered.Name != Candidate.Name)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Property mismatch for '{}' at index {}: '{}' registered '{}', '{}' registered '{}'. "
                    "Property order is part of the descriptor. Rebuild every module against the same headers.",
                    Name,
                    Index,
                    Existing.OwningModule.CStr(),
                    Registered.Name.CStr(),
                    Incoming.OwningModule.CStr(),
                    Candidate.Name.CStr()
                );
                return false;
            }

            if (!MetadataAgree(Registered.Metadata, Candidate.Metadata))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Property '{}' of '{}' has different reflected metadata between '{}' and '{}'. Rebuild every module against the same headers.",
                    Registered.Name.CStr(), Name, Existing.OwningModule.CStr(), Incoming.OwningModule.CStr());
                return false;
            }

            if (Registered.SourceOwnerName != Candidate.SourceOwnerName ||
                Registered.SourceMemberName != Candidate.SourceMemberName)
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Property '{}' of '{}' has different source/code-generation metadata between '{}' and '{}'. Rebuild every module against the same headers.",
                    Registered.Name.CStr(), Name, Existing.OwningModule.CStr(), Incoming.OwningModule.CStr());
                return false;
            }

            const bool bSameArrayElement =
                (!Registered.Array.ElementTypeName && !Candidate.Array.ElementTypeName) ||
                (Registered.Array.ElementTypeName && Candidate.Array.ElementTypeName &&
                 std::strcmp(Registered.Array.ElementTypeName, Candidate.Array.ElementTypeName) == 0);
            const bool bSameArrayShape =
                (Registered.Array.IsArray() == Candidate.Array.IsArray()) &&
                bSameArrayElement &&
                ((Registered.Array.Num != nullptr) == (Candidate.Array.Num != nullptr)) &&
                ((Registered.Array.GetConst != nullptr) == (Candidate.Array.GetConst != nullptr)) &&
                ((Registered.Array.GetMutable != nullptr) == (Candidate.Array.GetMutable != nullptr)) &&
                ((Registered.Array.Clear != nullptr) == (Candidate.Array.Clear != nullptr)) &&
                ((Registered.Array.AddDefault != nullptr) == (Candidate.Array.AddDefault != nullptr)) &&
                Registered.Array.bElementsAreReferences == Candidate.Array.bElementsAreReferences &&
                ((Registered.Array.ResolveReference != nullptr) == (Candidate.Array.ResolveReference != nullptr)) &&
                 ((Registered.Array.AssignReference != nullptr) == (Candidate.Array.AssignReference != nullptr)) &&
                SameValueShape(Registered.Array.ElementValueInfo, Candidate.Array.ElementValueInfo);
            const bool bSameMapTypes =
                OptionalTextEquals(Registered.Map.KeyTypeName, Candidate.Map.KeyTypeName) &&
                OptionalTextEquals(Registered.Map.ValueTypeName, Candidate.Map.ValueTypeName);
            const bool bSameMapShape =
                (Registered.Map.IsMap() == Candidate.Map.IsMap()) && bSameMapTypes &&
                ((Registered.Map.Num != nullptr) == (Candidate.Map.Num != nullptr)) &&
                ((Registered.Map.ForEach != nullptr) == (Candidate.Map.ForEach != nullptr)) &&
                ((Registered.Map.Clear != nullptr) == (Candidate.Map.Clear != nullptr)) &&
                ((Registered.Map.Contains != nullptr) == (Candidate.Map.Contains != nullptr)) &&
                ((Registered.Map.FindOrAdd != nullptr) == (Candidate.Map.FindOrAdd != nullptr)) &&
                ((Registered.Map.CreateKey != nullptr) == (Candidate.Map.CreateKey != nullptr)) &&
                ((Registered.Map.DestroyKey != nullptr) == (Candidate.Map.DestroyKey != nullptr)) &&
                Registered.Map.bKeysAreReferences == Candidate.Map.bKeysAreReferences &&
                ((Registered.Map.ResolveKeyReference != nullptr) == (Candidate.Map.ResolveKeyReference != nullptr)) &&
                Registered.Map.bValuesAreReferences == Candidate.Map.bValuesAreReferences &&
                ((Registered.Map.ResolveValueReference != nullptr) == (Candidate.Map.ResolveValueReference != nullptr)) &&
                 ((Registered.Map.AssignValueReference != nullptr) == (Candidate.Map.AssignValueReference != nullptr)) &&
                SameValueShape(Registered.Map.KeyValueInfo, Candidate.Map.KeyValueInfo) &&
                SameValueShape(Registered.Map.MappedValueInfo, Candidate.Map.MappedValueInfo);
            if (!bSameArrayShape || !bSameMapShape || std::strcmp(TypeIdentity(Registered), TypeIdentity(Candidate)) != 0)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Property '{}' of '{}' has type '{}' according to '{}', but '{}' according to '{}'. "
                    "Rebuild every module against the same headers.",
                    Registered.Name.CStr(),
                    Name,
                    TypeIdentity(Registered),
                    Existing.OwningModule.CStr(),
                    TypeIdentity(Candidate),
                    Incoming.OwningModule.CStr()
                );
                return false;
            }

            if (Registered.IsReadOnly() != Candidate.IsReadOnly())
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Property '{}' of '{}' is {} according to '{}' and {} according to '{}'. "
                    "Rebuild every module against the same headers.",
                    Registered.Name.CStr(),
                    Name,
                    Registered.IsReadOnly() ? "read-only" : "mutable",
                    Existing.OwningModule.CStr(),
                    Candidate.IsReadOnly() ? "read-only" : "mutable",
                    Incoming.OwningModule.CStr()
                );
                return false;
            }
            // Reference-ness changes what visitation follows and what a consumer may treat
            // as a live object, so two modules that disagree about it describe the property
            // differently even though the member pointer is the same.
            if (Registered.Reference != Candidate.Reference ||
                ((Registered.AssignReference != nullptr) != (Candidate.AssignReference != nullptr)))
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Property '{}' of '{}' is {} according to '{}' and {} according to '{}'. "
                    "Rebuild every module against the same headers.",
                    Registered.Name.CStr(),
                    Name,
                    DescribeReference(Registered.Reference),
                    Existing.OwningModule.CStr(),
                    DescribeReference(Candidate.Reference),
                    Incoming.OwningModule.CStr()
                );
                return false;
            }
        }

        return FunctionsAgree(Existing, Incoming);
    }
    
    // ==========================================================================
    // Module unregistration plan
    //
    // A module leaves as a unit. Every type it owns is a candidate; a candidate has to stay
    // when a type that is *not* leaving refers to it, because that referrer would keep a
    // pointer into metadata this call is about to erase. A per-call reverse reference graph
    // propagates blockers through the candidate set in linear time before anything is removed.
    //
    // References between the module's own types never block: they are removed in the same
    // call, so no referrer outlives its referent.
    //
    // Returns true when the plan covers every type the module owns. Logs one line per type
    // that has to stay; it never mutates the registry.
    // ==========================================================================
    bool PlanModuleUnregistration(const FString& ModuleName, TArray<FString>& OutRemovable)
    {
        OutRemovable.Empty();

        TSet<FString> Candidates;
        TMap<FString, TArray<FString>> ReferrersByTarget;
        TMap<FString, TArray<FString>> TargetsByReferrer;

        auto AddEdge = [&](const FString& Referrer, const FString& Target)
        {
            if (Target.IsEmpty()) return;
            TArray<FString>* Referrers = ReferrersByTarget.Find(Target);
            if (!Referrers)
            {
                ReferrersByTarget.Add(Target, TArray<FString>{});
                Referrers = ReferrersByTarget.Find(Target);
            }
            Referrers->Add(Referrer);
            TArray<FString>* Targets = TargetsByReferrer.Find(Referrer);
            if (!Targets)
            {
                TargetsByReferrer.Add(Referrer, TArray<FString>{});
                Targets = TargetsByReferrer.Find(Referrer);
            }
            Targets->Add(Target);
        };
        auto AddTypeEdge = [&](const FString& Referrer, const FTypeInfo* Pointer, const char* Name)
        {
            if (Name && *Name) AddEdge(Referrer, FString(Name));
            if (Pointer) AddEdge(Referrer, Pointer->Name);
        };

        auto AddValueEdges = [&](auto&& Self, const FString& Referrer, const FPropertyValueInfo* Value) -> void
        {
            if (!Value)
                return;
            switch (Value->Kind)
            {
            case EPropertyValueKind::Value:
                AddTypeEdge(Referrer, Value->Type, Value->TypeName);
                break;
            case EPropertyValueKind::Array:
                if (Value->Array.ElementValueInfo)
                    Self(Self, Referrer, Value->Array.ElementValueInfo);
                else if (!Value->Array.bElementsAreReferences)
                    AddTypeEdge(Referrer, Value->Array.ElementType, Value->Array.ElementTypeName);
                break;
            case EPropertyValueKind::Map:
                if (Value->Map.KeyValueInfo)
                    Self(Self, Referrer, Value->Map.KeyValueInfo);
                else if (!Value->Map.bKeysAreReferences)
                    AddTypeEdge(Referrer, Value->Map.KeyType, Value->Map.KeyTypeName);
                if (Value->Map.MappedValueInfo)
                    Self(Self, Referrer, Value->Map.MappedValueInfo);
                else if (!Value->Map.bValuesAreReferences)
                    AddTypeEdge(Referrer, Value->Map.ValueType, Value->Map.ValueTypeName);
                break;
            case EPropertyValueKind::EngineObjectReference:
            default:
                // An engine-object reference names a runtime object, not a reflected
                // value type. Its pointer spelling is intentionally not a dependency.
                break;
            }
        };

        for (const auto& Pair : Storage().Types)
        {
            if (Pair.second.OwningModule == ModuleName)
            {
                OutRemovable.Add(Pair.first);
                Candidates.Add(Pair.first);
            }

            const FTypeInfo& Referrer = Pair.second;
            for (const FPropertyInfo& Property : Referrer.Properties)
            {
                if (Property.Array.IsArray() && Property.Array.ElementValueInfo)
                {
                    AddValueEdges(AddValueEdges, Pair.first, Property.Array.ElementValueInfo);
                }
                else if (Property.Map.IsMap() && Property.Map.KeyValueInfo && Property.Map.MappedValueInfo)
                {
                    AddValueEdges(AddValueEdges, Pair.first, Property.Map.KeyValueInfo);
                    AddValueEdges(AddValueEdges, Pair.first, Property.Map.MappedValueInfo);
                }
                else
                {
                    AddTypeEdge(Pair.first, Property.Type, Property.TypeName);
                    if (Property.Array.IsArray())
                        AddTypeEdge(Pair.first, Property.Array.ElementType, Property.Array.ElementTypeName);
                    if (Property.Map.IsMap())
                    {
                        if (!Property.Map.bKeysAreReferences)
                            AddTypeEdge(Pair.first, Property.Map.KeyType, Property.Map.KeyTypeName);
                        if (!Property.Map.bValuesAreReferences)
                            AddTypeEdge(Pair.first, Property.Map.ValueType, Property.Map.ValueTypeName);
                    }
                }
            }
            for (const FFunctionInfo& Function : Referrer.Functions)
            {
                AddTypeEdge(Pair.first, Function.ReturnType, Function.ReturnTypeName);
                for (const FParameterInfo& Parameter : Function.Parameters)
                    AddTypeEdge(Pair.first, Parameter.Type, Parameter.TypeName);
            }
        }

        const int32_t OwnedCount = OutRemovable.Num();
        TSet<FString> Blocked;
        TMap<FString, FString> BlockerByCandidate;
        TArray<FString> Pending;
        for (const FString& Candidate : OutRemovable)
        {
            const TArray<FString>* Referrers = ReferrersByTarget.Find(Candidate);
            if (!Referrers) continue;
            for (const FString& Referrer : *Referrers)
            {
                if (!Candidates.Contains(Referrer))
                {
                    Blocked.Add(Candidate);
                    BlockerByCandidate.Add(Candidate, Referrer);
                    Pending.Add(Candidate);
                    break;
                }
            }
        }

        for (int32_t Index = 0; Index < Pending.Num(); ++Index)
        {
            const FString& BlockedReferrer = Pending[Index];
            const TArray<FString>* Targets = TargetsByReferrer.Find(BlockedReferrer);
            if (!Targets) continue;
            for (const FString& Target : *Targets)
            {
                if (Candidates.Contains(Target) && Blocked.Add(Target))
                {
                    BlockerByCandidate.Add(Target, BlockedReferrer);
                    Pending.Add(Target);
                }
            }
        }

        for (int32_t Index = OutRemovable.Num() - 1; Index >= 0; --Index)
        {
            const FString CandidateName = OutRemovable[Index];
            if (!Blocked.Contains(CandidateName)) continue;
            const FString* BlockerName = BlockerByCandidate.Find(CandidateName);
            const FTypeInfo* Blocker = BlockerName ? Storage().Types.Find(*BlockerName) : nullptr;
            const FTypeInfo* Candidate = Storage().Types.Find(CandidateName);
            FTypeReference Reference;
            if (Blocker && Candidate && FindTypeReference(*Blocker, *Candidate, Reference))
            {
                TELOS_LOG(LogCore, Warning,
                    "[ReflectionRegistry] Type '{}' of module '{}' cannot be unregistered: {} '{}'{} of '{}' (module '{}') refers to it. Unregister the referring type first.",
                    CandidateName.CStr(), ModuleName.CStr(), Reference.Kind, Reference.Name,
                    Reference.Detail ? " (parameter)" : "", Blocker->Name.CStr(), Blocker->OwningModule.CStr());
            }
            OutRemovable.RemoveAt(Index);
        }

        return OutRemovable.Num() == OwnedCount;
    }

    // ==========================================================================
    // Built-in value types
    //
    // Values whose layout and semantics the compiler already knows: no reflected
    // members, but a real size, and whatever copy/compare operations C++ provides.
    // Registering them once here means every module's property list resolves a
    // 'float' or an 'FString' member instead of each module registering the same
    // primitives again.
    //
    // Aliases are absent on purpose: int32_t is int on this platform and
    // QualifiedTypeName<int32_t>() already returns "int", so listing both would
    // only produce a duplicate registration of the same name.
    //
    // FString is a value type with no object-runtime semantics. It is described as
    // a Struct with no properties: the registry knows its size, can construct,
    // copy, destroy and compare it, but does not pretend to model its internals.
    // ==========================================================================
    void EnsureBuiltinTypes(FReflectionRegistry& Registry)
    {
        // Set before registering. RegisterType(FTypeInfo) calls back into this function,
        // and a second pass over the same list would recurse without making progress.
        static bool bRegistered = false;
        if (bRegistered)
        {
            return;
        }
        bRegistered = true;

        Registry.RegisterType<bool>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<char>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<signed char>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<unsigned char>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<wchar_t>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<char8_t>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<char16_t>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<char32_t>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<short>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<unsigned short>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<int>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<unsigned int>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<long>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<unsigned long>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<long long>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<unsigned long long>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<float>(BuiltinModuleName, ETypeKind::Primitive);
        Registry.RegisterType<double>(BuiltinModuleName, ETypeKind::Primitive);

        Registry.RegisterType<FString>(BuiltinModuleName, ETypeKind::Struct);
    }
}

FReflectionRegistry& FReflectionRegistry::Get()
{
    static FReflectionRegistry Instance;

    // Installed on first access rather than during static initialization: module code may
    // register a type before main() runs, and the registry has to be complete by then.
    // The owning module also installs the built-ins explicitly when it starts (RObject.cpp),
    // so in the normal boot order they are registered at a known, early point.
    EnsureBuiltinTypes(Instance);
    return Instance;
}

bool FReflectionRegistry::RegisterModulePackage(
    const FString& ModuleName,
    const FString& PackagePath)
{
    CheckReflectionRegistryThread("RegisterModulePackage");
    if (ModuleName.IsEmpty() || PackagePath.IsEmpty() ||
        PackagePath.CStr()[0] != '/' ||
        PackagePath.CStr()[PackagePath.Len() - 1] == '/' ||
        PackagePath.CStr()[PackagePath.Len() - 1] == '.')
    {
        TELOS_LOG(LogCore, Error,
            "[ReflectionRegistry] Refusing invalid package contribution '{}' -> '{}'. Package paths must be absolute virtual paths without a trailing separator.",
            ModuleName.CStr(), PackagePath.CStr());
        return false;
    }

    bool bHasOwnedTypes = false;
    for (const auto& Type : Storage().Types)
        if (Type.second.OwningModule == ModuleName)
        {
            bHasOwnedTypes = true;
            break;
        }

    if (FString* Existing = Storage().ModulePackages.Find(ModuleName))
    {
        if (*Existing == PackagePath)
        {
            return true;
        }

        TELOS_LOG(LogCore, Error,
            "[ReflectionRegistry] Module '{}' already contributes package '{}'; it cannot also contribute '{}' as its default package.",
            ModuleName.CStr(), Existing->CStr(), PackagePath.CStr());
        return false;
    }

    if (bHasOwnedTypes)
    {
        TELOS_LOG(LogCore, Error,
            "[ReflectionRegistry] Cannot add package '{}' to module '{}' after its types have been registered; type paths are immutable for the module lifetime.",
            PackagePath.CStr(), ModuleName.CStr());
        return false;
    }

    for (const auto& Pair : Storage().ModulePackages)
    {
        if (Pair.second == PackagePath)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Package path '{}' is already contributed by module '{}'; package paths must be unique in the initial one-package-per-module model.",
                PackagePath.CStr(), Pair.first.CStr());
            return false;
        }
    }

    Storage().ModulePackages.Add(ModuleName, PackagePath);
    return true;
}

bool FReflectionRegistry::UnregisterModulePackages(const FString& ModuleName)
{
    CheckReflectionRegistryThread("UnregisterModulePackages");
    for (const auto& Type : Storage().Types)
    {
        if (Type.second.OwningModule == ModuleName)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Cannot remove package identity for module '{}' while type '{}' remains registered.",
                ModuleName.CStr(), Type.first.CStr());
            return false;
        }
    }
    Storage().ModulePackages.Remove(ModuleName);
    return true;
}

FString FReflectionRegistry::GetModulePackagePath(const FString& ModuleName) const
{
    CheckReflectionRegistryThread("GetModulePackagePath");
    const FString* PackagePath = Storage().ModulePackages.Find(ModuleName);
    return PackagePath ? *PackagePath : FString();
}

ETypeRegistrationResult FReflectionRegistry::RegisterType(FTypeInfo Info)
{
    CheckReflectionRegistryThread("RegisterType");
    EnsureBuiltinTypes(*this);

    if (Info.Name.IsEmpty())
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ReflectionRegistry] Refusing to register a type with no name (module '{}').",
            Info.OwningModule.CStr()
        );
        return ETypeRegistrationResult::Failed;
    }

    if (Info.OwningModule.IsEmpty())
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ReflectionRegistry] Refusing to register '{}': it has no owning module, so nothing could ever unregister it.",
            Info.Name.CStr()
        );
        return ETypeRegistrationResult::Failed;
    }

    if (Info.PathModuleName.IsEmpty())
    {
        // The low-level descriptor API cannot infer the caller's build target.
        // Template registration helpers set this explicitly from that module's
        // compile definitions; hand-built descriptors default to their owner ID.
        Info.PathModuleName = Info.OwningModule;
    }

    if (Info.PackagePath.IsEmpty())
    {
        Info.PackagePath = GetModulePackagePath(Info.OwningModule);
    }

    const FString ExpectedPath = MakeReflectedTypePath(Info.PackagePath, Info.PathModuleName, Info.Name);
    if (!Info.Path.IsEmpty() && Info.Path != ExpectedPath)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ReflectionRegistry] Refusing to register '{}': supplied reflected path '{}' does not match canonical path '{}'.",
            Info.Name.CStr(),
            Info.Path.CStr(),
            ExpectedPath.CStr()
        );
        return ETypeRegistrationResult::Failed;
    }
    Info.Path = ExpectedPath;

    if (Info.Kind == ETypeKind::Enum)
    {
        if (!Info.EnumUnderlyingTypeName ||
            !IsSupportedEnumUnderlyingType(Info.EnumUnderlyingTypeName) ||
            Info.EnumUnderlyingSize == 0 ||
            Info.EnumUnderlyingSize != Info.Size)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Refusing to register enum '{}': its underlying type metadata is missing or inconsistent.",
                Info.Name.CStr());
            return ETypeRegistrationResult::Failed;
        }
        const FTypeInfo* UnderlyingType = Storage().Types.Find(FString(Info.EnumUnderlyingTypeName));
        if (!UnderlyingType || UnderlyingType->Kind != ETypeKind::Primitive ||
            UnderlyingType->Size != Info.EnumUnderlyingSize)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Refusing to register enum '{}': underlying type '{}' is not a registered primitive of the expected size.",
                Info.Name.CStr(), Info.EnumUnderlyingTypeName);
            return ETypeRegistrationResult::Failed;
        }
    }
    else if (Info.EnumUnderlyingTypeName || Info.EnumUnderlyingSize != 0 || Info.bEnumUnderlyingSigned)
    {
        TELOS_LOG(LogCore, Error,
            "[ReflectionRegistry] Refusing to register non-enum '{}': enum underlying-type metadata was supplied.",
            Info.Name.CStr());
        return ETypeRegistrationResult::Failed;
    }

    if (Info.Kind == ETypeKind::Enum)
    {
        for (int32_t Index = 0; Index < Info.EnumValues.Num(); ++Index)
        {
            const FEnumValueInfo& Value = Info.EnumValues[Index];
            if (Value.Name.IsEmpty() || Value.bIsSigned != Info.bEnumUnderlyingSigned)
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Refusing enum '{}': enumerator at index {} has an empty name or incompatible signedness.",
                    Info.Name.CStr(), Index);
                return ETypeRegistrationResult::Failed;
            }
            if (Value.bIsSigned)
            {
                const int32_t BitCount = static_cast<int32_t>(Info.EnumUnderlyingSize * 8);
                const int64_t Minimum = BitCount == 64
                    ? std::numeric_limits<int64_t>::min()
                    : -(int64_t{1} << (BitCount - 1));
                const int64_t Maximum = BitCount == 64
                    ? std::numeric_limits<int64_t>::max()
                    : (int64_t{1} << (BitCount - 1)) - 1;
                const uint64_t Mask = BitCount == 64
                    ? std::numeric_limits<uint64_t>::max()
                    : (uint64_t{1} << BitCount) - 1;
                if (Value.SignedValue < Minimum || Value.SignedValue > Maximum ||
                    Value.ValueBits != (static_cast<uint64_t>(Value.SignedValue) & Mask))
                {
                    TELOS_LOG(LogCore, Error,
                        "[ReflectionRegistry] Refusing enum '{}': signed enumerator '{}' has inconsistent or out-of-range value bits.",
                        Info.Name.CStr(), Value.Name.CStr());
                    return ETypeRegistrationResult::Failed;
                }
            }
            else
            {
                const int32_t BitCount = static_cast<int32_t>(Info.EnumUnderlyingSize * 8);
                const uint64_t Mask = BitCount == 64
                    ? std::numeric_limits<uint64_t>::max()
                    : (uint64_t{1} << BitCount) - 1;
                if (Value.SignedValue != 0 || (Value.ValueBits & ~Mask) != 0)
                {
                    TELOS_LOG(LogCore, Error,
                        "[ReflectionRegistry] Refusing enum '{}': unsigned enumerator '{}' has inconsistent or out-of-range value bits.",
                        Info.Name.CStr(), Value.Name.CStr());
                    return ETypeRegistrationResult::Failed;
                }
            }
            for (int32_t Previous = 0; Previous < Index; ++Previous)
            {
                if (Info.EnumValues[Previous].Name == Value.Name)
                {
                    TELOS_LOG(LogCore, Error,
                        "[ReflectionRegistry] Refusing enum '{}': enumerator name '{}' is duplicated.",
                        Info.Name.CStr(), Value.Name.CStr());
                    return ETypeRegistrationResult::Failed;
                }
            }
        }
    }
    else if (Info.EnumValues.Num() != 0)
    {
        TELOS_LOG(LogCore, Error,
            "[ReflectionRegistry] Refusing non-enum '{}': enumerator metadata was supplied.",
            Info.Name.CStr());
        return ETypeRegistrationResult::Failed;
    }

    if (Info.Size == 0 || Info.Alignment == 0)
    {
        // sizeof is never zero for a complete object type. A descriptor that says
        // otherwise was not built by a type-aware registration.
        TELOS_LOG(
            LogCore,
            Error,
            "[ReflectionRegistry] Refusing to register '{}': it describes no storage (sizeof={}, alignof={}).",
            Info.Name.CStr(),
            Info.Size,
            Info.Alignment
        );
        return ETypeRegistrationResult::Failed;
    }

    // Every property descriptor must be usable by a consumer before it enters the table:
    // a name-less property, a missing const accessor, or a member type that neither carries
    // an interned identity nor a resolved type would otherwise only fail later, at the first
    // consumer that reaches it. That is a defect in the descriptor, not in the data.
    for (int32_t Index = 0; Index < Info.Properties.Num(); ++Index)
    {
        const FPropertyInfo& Property = Info.Properties[Index];

        if (Property.Name.IsEmpty())
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': property at index {} has no name.",
                Info.Name.CStr(),
                Index
            );
            return ETypeRegistrationResult::Failed;
        }

        if (!Property.GetConst)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': property '{}' has no const accessor.",
                Info.Name.CStr(),
                Property.Name.CStr()
            );
            return ETypeRegistrationResult::Failed;
        }

        if (!IsResolvedTypeConsistent(Property.TypeName, Property.Type) ||
            !IsResolvedTypeConsistent(Property.Array.ElementTypeName, Property.Array.ElementType) ||
            !IsResolvedTypeConsistent(Property.Map.KeyTypeName, Property.Map.KeyType) ||
            !IsResolvedTypeConsistent(Property.Map.ValueTypeName, Property.Map.ValueType))
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Refusing to register '{}': property '{}' has a type pointer that does not resolve to its declared type name.",
                Info.Name.CStr(), Property.Name.CStr());
            return ETypeRegistrationResult::Failed;
        }

        if (Property.Array.IsArray())
        {
            if (!Property.Array.Num || !Property.Array.GetConst || !Property.Array.GetMutable ||
                !Property.Array.Clear || !Property.Array.ElementTypeName || !*Property.Array.ElementTypeName ||
                Property.Type || Property.Reference != EPropertyReference::None || Property.ResolveReference ||
                (Property.Array.bElementsAreReferences != (Property.Array.ResolveReference != nullptr)) ||
                 (Property.Array.bElementsAreReferences &&
                  !Property.Array.AssignReference))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Refusing to register '{}': array property '{}' has incomplete or conflicting metadata.",
                    Info.Name.CStr(), Property.Name.CStr());
                return ETypeRegistrationResult::Failed;
            }
        }
        else if (Property.Array.ElementType || Property.Array.ElementValueInfo ||
                 Property.Array.Num || Property.Array.GetConst || Property.Array.GetMutable ||
                 Property.Array.Clear || Property.Array.AddDefault ||
                 Property.Array.bElementsAreReferences || Property.Array.ResolveReference ||
                 Property.Array.AssignReference)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Refusing to register '{}': property '{}' has array operations without an element type.",
                Info.Name.CStr(), Property.Name.CStr());
            return ETypeRegistrationResult::Failed;
        }

        if (Property.Map.IsMap())
        {
            if (!Property.Map.KeyTypeName || !*Property.Map.KeyTypeName ||
                !Property.Map.ValueTypeName || !*Property.Map.ValueTypeName ||
                !Property.Map.Num || !Property.Map.ForEach || !Property.Map.Clear ||
                !Property.Map.Contains || !Property.Map.FindOrAdd ||
                !Property.Map.CreateKey || !Property.Map.DestroyKey ||
                Property.Array.IsArray() || Property.Type ||
                Property.Reference != EPropertyReference::None || Property.ResolveReference ||
                (Property.Map.bKeysAreReferences != (Property.Map.ResolveKeyReference != nullptr)) ||
                (Property.Map.bValuesAreReferences != (Property.Map.ResolveValueReference != nullptr)) ||
                 (Property.Map.bValuesAreReferences &&
                  !Property.Map.AssignValueReference))
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionRegistry] Refusing to register '{}': map property '{}' has incomplete or conflicting metadata.",
                    Info.Name.CStr(), Property.Name.CStr());
                return ETypeRegistrationResult::Failed;
            }
        }
        else if (Property.Map.KeyType || Property.Map.ValueType ||
                 Property.Map.KeyValueInfo || Property.Map.MappedValueInfo ||
                 Property.Map.Num || Property.Map.ForEach || Property.Map.Clear ||
                 Property.Map.Contains || Property.Map.FindOrAdd || Property.Map.CreateKey ||
                 Property.Map.DestroyKey || Property.Map.bKeysAreReferences ||
                 Property.Map.ResolveKeyReference || Property.Map.bValuesAreReferences ||
                 Property.Map.ResolveValueReference || Property.Map.AssignValueReference)
        {
            TELOS_LOG(LogCore, Error,
                "[ReflectionRegistry] Refusing to register '{}': property '{}' has map operations without key/value type identities.",
                Info.Name.CStr(), Property.Name.CStr());
            return ETypeRegistrationResult::Failed;
        }

        if (Property.Reference == EPropertyReference::None && !Property.Type && !Property.TypeName)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': property '{}' carries no type identity.",
                Info.Name.CStr(),
                Property.Name.CStr()
            );
            return ETypeRegistrationResult::Failed;
        }
        // The reference flag and its accessor are one fact stored twice. A consumer trusts
        // the flag, so a mismatch would either hide a live reference from visitation or make
        // it call a null accessor. Accept neither half.
        if (Property.Reference != EPropertyReference::None &&
            !Property.ResolveReference)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': property '{}' is marked as an engine reference but has no accessor.",
                Info.Name.CStr(),
                Property.Name.CStr()
            );
            return ETypeRegistrationResult::Failed;
        }

        if (Property.Reference != EPropertyReference::None &&
            Property.AssignReference && Property.IsReadOnly())
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': read-only reference property '{}' exposes an assignment callback.",
                Info.Name.CStr(),
                Property.Name.CStr()
            );
            return ETypeRegistrationResult::Failed;
        }

        if (Property.Reference == EPropertyReference::None &&
            (Property.ResolveReference || Property.AssignReference))
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': property '{}' has a reference accessor but is not marked as a reference.",
                Info.Name.CStr(),
                Property.Name.CStr()
            );
            return ETypeRegistrationResult::Failed;
        }
    }

    // Property names are unique within one type. The lookup is by name, so a duplicate
    // would silently shadow the member it is allowed to shadow nobody.
    for (int32_t Index = 0; Index < Info.Properties.Num(); ++Index)
    {
        const FPropertyInfo& Property = Info.Properties[Index];
        for (int32_t OtherIndex = 0; OtherIndex < Index; ++OtherIndex)
        {
            const FPropertyInfo& Other = Info.Properties[OtherIndex];
            if (Other.Name == Property.Name)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': properties '{}' and '{}' have the same name.",
                    Info.Name.CStr(),
                    Other.Name.CStr(),
                    Property.Name.CStr()
                );
                return ETypeRegistrationResult::Failed;
            }
        }
    }
    
    // Every function descriptor is validated on its own first: names, return shape, parameter
    // shapes and the invoker/reason pair. Then the lookup key is checked for duplicates.
    // Invoke may be null: the metadata describes the signature even when the invocation layer
    // does not support it yet.
    for (int32_t Index = 0; Index < Info.Functions.Num(); ++Index)
    {
        const FFunctionInfo& Function = Info.Functions[Index];

        if (!ValidateFunction(Function, Info.Name))
        {
            return ETypeRegistrationResult::Failed;
        }

        for (int32_t OtherIndex = 0; OtherIndex < Index; ++OtherIndex)
        {
            const FFunctionInfo& Other = Info.Functions[OtherIndex];
            if (Other.Name == Function.Name)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ReflectionRegistry] Refusing to register '{}': functions '{}' and '{}' have the same name. "
                    "Overloaded functions need distinct reflected names.",
                    Info.Name.CStr(),
                    Other.Name.CStr(),
                    Function.Name.CStr()
                );
                return ETypeRegistrationResult::Failed;
            }
        }
    }

    if (const FTypeInfo* Existing = Storage().Types.Find(Info.Name))
    {
        if (!DescriptorsAgree(*Existing, Info))
        {
            return ETypeRegistrationResult::Failed;
        }

        // A header-defined type is compiled into every module that includes it, so a
        // second descriptor is expected. The first registrant owns the metadata; its
        // module boots first because including the header requires depending on it.
        TELOS_LOG(
            LogCore,
            Verbose,
            "[ReflectionRegistry] '{}' already registered by '{}'; ignoring the duplicate from '{}'.",
            Info.Name.CStr(),
            Existing->OwningModule.CStr(),
            Info.OwningModule.CStr()
        );
        return ETypeRegistrationResult::AlreadyRegistered;
    }

    // A path must identify exactly one registered C++ type.
    if (const FString* ExistingName = Storage().TypesByPath.Find(Info.Path))
    {
        if (*ExistingName != Info.Name)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ReflectionRegistry] Refusing to register '{}': reflected path '{}' is already claimed by '{}'.",
                Info.Name.CStr(),
                Info.Path.CStr(),
                ExistingName->CStr()
            );
            return ETypeRegistrationResult::Failed;
        }
    }

    // Keep the name for the log line: the descriptor is moved into the table below.
    const FString RegisteredName = Info.Name;

    FTypeInfo& Registered = Storage().Types.FindOrAdd(Info.Name);
    Registered = std::move(Info);
    Storage().TypesByPath.Add(Registered.Path, Registered.Name);

    // Member types may have been registered after the type that names them, so resolve
    // every property that is still waiting, not just the new type's. Registration is a
    // module-load-time operation; the quadratic scan is not on a hot path.
    ResolveTypeReferences();

    TELOS_LOG(
        LogCore,
        Verbose,
        "[ReflectionRegistry] Registered type '{}' (module '{}').",
        RegisteredName.CStr(),
        Registered.OwningModule.CStr()
    );
    return ETypeRegistrationResult::Registered;
}

FTypeInfoHandle FReflectionRegistry::FindTypeHandle(const FString& Name) const
{
    CheckReflectionRegistryThread("FindTypeHandle");
    const FTypeInfo* Type = Storage().Types.Find(Name);
    if (!Type)
        return {};

    FModuleLease Lease(Type->OwningModule);
    if (!Lease.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[ReflectionRegistry] Could not pin module '{}' while acquiring metadata for '{}'.",
            Type->OwningModule.CStr(), Type->Name.CStr());
        return {};
    }
    return FTypeInfoHandle(Type, std::move(Lease));
}

FTypeInfoHandle FReflectionRegistry::FindTypeHandle(const char* Name) const
{
    CheckReflectionRegistryThread("FindTypeHandle");
    return Name && *Name ? FindTypeHandle(FString(Name)) : FTypeInfoHandle{};
}

FTypeInfoHandle FReflectionRegistry::FindTypeByPathHandle(const FString& Path) const
{
    CheckReflectionRegistryThread("FindTypeByPathHandle");
    const FString* Name = Storage().TypesByPath.Find(Path);
    const FTypeInfo* Type = Name ? Storage().Types.Find(*Name) : nullptr;
    if (!Type)
        return {};

    FModuleLease Lease(Type->OwningModule);
    if (!Lease.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[ReflectionRegistry] Could not pin module '{}' while acquiring metadata for '{}'.",
            Type->OwningModule.CStr(), Type->Name.CStr());
        return {};
    }
    return FTypeInfoHandle(Type, std::move(Lease));
}

FTypeInfoHandle FReflectionRegistry::FindTypeByPathHandle(const char* Path) const
{
    CheckReflectionRegistryThread("FindTypeByPathHandle");
    return Path && *Path ? FindTypeByPathHandle(FString(Path)) : FTypeInfoHandle{};
}

bool FReflectionRegistry::UnregisterType(const FString& Name, const FString& ModuleName)
{
    CheckReflectionRegistryThread("UnregisterType");
    if (Name.IsEmpty())
    {
        return true;
    }

    FTypeInfo* Existing = Storage().Types.Find(Name);
    if (!Existing)
    {
        // Already removed. A finalization pass that is retried must report success.
        return true;
    }

    // Another module's copy of the same header-defined descriptor is a no-op: removing
    // metadata the owner still relies on would delete it out from under that module.
    if (Existing->OwningModule != ModuleName)
    {
        return true;
    }

    // A live property or function signature holds FTypeInfo* for its value type. Removing
    // this type now would leave that pointer dangling while the referring type is still
    // findable. Refuse and let the caller retry after the referring type is gone.
    // Same-module referrers are included: module unregistration retries until a pass makes
    // no progress.
    for (const auto& Pair : Storage().Types)
    {
        const FTypeInfo& Other = Pair.second;
        if (&Other == Existing)
        {
            continue;
        }

        FTypeReference Reference;
        if (FindTypeReference(Other, *Existing, Reference))
        {
            TELOS_LOG(
               LogCore,
               Warning,
               "[ReflectionRegistry] Delaying unregistration of type '{}': {} '{}' of '{}' (module '{}') still refers to it.",
               Name.CStr(),
               Reference.Kind,
               Reference.Name,
               Other.Name.CStr(),
               Other.OwningModule.CStr()
           );
            return false;
        }
    }

    Storage().TypesByPath.Remove(Existing->Path);
    Storage().Types.Remove(Name);
    TELOS_LOG(
        LogCore,
        Verbose,
        "[ReflectionRegistry] Unregistered type '{}' (module '{}').",
        Name.CStr(),
        ModuleName.CStr()
    );
    return true;
}

bool FReflectionRegistry::UnregisterType(const char* Name, const FString& ModuleName)
{
    CheckReflectionRegistryThread("UnregisterType");
    if (!Name || !*Name)
    {
        return true;
    }
    return UnregisterType(FString(Name), ModuleName);
}

bool FReflectionRegistry::UnregisterModuleTypes(const FString& ModuleName)
{
    CheckReflectionRegistryThread("UnregisterModuleTypes");
    TArray<FString> Removable;
    if (!PlanModuleUnregistration(ModuleName, Removable))
    {
        // Atomic by design: a module that cannot leave completely keeps every type it owns.
        // Removing the types that happen to be unblocked would leave the module half gone
        // while its library stays loaded, and a retry would then remove referrers whose
        // referents are already absent.
        return false;
    }

    for (const FString& Name : Removable)
    {
        if (const FTypeInfo* Type = Storage().Types.Find(Name))
        {
            Storage().TypesByPath.Remove(Type->Path);
        }
        Storage().Types.Remove(Name);
        TELOS_LOG(
            LogCore,
            Verbose,
            "[ReflectionRegistry] Unregistered type '{}' (module '{}').",
            Name.CStr(),
            ModuleName.CStr()
        );
    }

    UnregisterModulePackages(ModuleName);
    return true;
}

bool FReflectionRegistry::CanUnregisterModuleTypes(const FString& ModuleName) const
{
    CheckReflectionRegistryThread("CanUnregisterModuleTypes");
    TArray<FString> Removable;
    return PlanModuleUnregistration(ModuleName, Removable);
}


void FReflectionRegistry::ResolveTypeReferences()
{
    CheckReflectionRegistryThread("ResolveTypeReferences");

    auto ResolveValue = [&](auto&& Self, FPropertyValueInfo* Value) -> void
    {
        if (!Value)
            return;
        switch (Value->Kind)
        {
        case EPropertyValueKind::Value:
            if (!Value->Type && Value->TypeName)
                Value->Type = Storage().Types.Find(FString(Value->TypeName));
            break;
        case EPropertyValueKind::Array:
        {
            FArrayPropertyInfo& Array = Value->Array;
            Self(Self, Array.ElementValueInfo);
            if (Array.ElementValueInfo)
                Array.ElementType = Array.ElementValueInfo->Kind == EPropertyValueKind::Value
                    ? Array.ElementValueInfo->Type : nullptr;
            else if (!Array.bElementsAreReferences && !Array.ElementType && Array.ElementTypeName)
                Array.ElementType = Storage().Types.Find(FString(Array.ElementTypeName));
            break;
        }
        case EPropertyValueKind::Map:
        {
            FMapPropertyInfo& Map = Value->Map;
            Self(Self, Map.KeyValueInfo);
            Self(Self, Map.MappedValueInfo);
            if (Map.KeyValueInfo)
                Map.KeyType = Map.KeyValueInfo->Kind == EPropertyValueKind::Value
                    ? Map.KeyValueInfo->Type : nullptr;
            else if (!Map.bKeysAreReferences && !Map.KeyType && Map.KeyTypeName)
                Map.KeyType = Storage().Types.Find(FString(Map.KeyTypeName));
            if (Map.MappedValueInfo)
                Map.ValueType = Map.MappedValueInfo->Kind == EPropertyValueKind::Value
                    ? Map.MappedValueInfo->Type : nullptr;
            else if (!Map.bValuesAreReferences && !Map.ValueType && Map.ValueTypeName)
                Map.ValueType = Storage().Types.Find(FString(Map.ValueTypeName));
            break;
        }
        case EPropertyValueKind::EngineObjectReference:
        default:
            break;
        }
    };

    auto ResolveArray = [&](FArrayPropertyInfo& Array)
    {
        if (Array.ElementValueInfo)
        {
            ResolveValue(ResolveValue, Array.ElementValueInfo);
            Array.ElementType = Array.ElementValueInfo->Kind == EPropertyValueKind::Value
                ? Array.ElementValueInfo->Type : nullptr;
        }
        else if (!Array.bElementsAreReferences && !Array.ElementType && Array.ElementTypeName)
            Array.ElementType = Storage().Types.Find(FString(Array.ElementTypeName));
    };

    auto ResolveMap = [&](FMapPropertyInfo& Map)
    {
        if (Map.KeyValueInfo)
        {
            ResolveValue(ResolveValue, Map.KeyValueInfo);
            Map.KeyType = Map.KeyValueInfo->Kind == EPropertyValueKind::Value
                ? Map.KeyValueInfo->Type : nullptr;
        }
        else if (!Map.bKeysAreReferences && !Map.KeyType && Map.KeyTypeName)
            Map.KeyType = Storage().Types.Find(FString(Map.KeyTypeName));

        if (Map.MappedValueInfo)
        {
            ResolveValue(ResolveValue, Map.MappedValueInfo);
            Map.ValueType = Map.MappedValueInfo->Kind == EPropertyValueKind::Value
                ? Map.MappedValueInfo->Type : nullptr;
        }
        else if (!Map.bValuesAreReferences && !Map.ValueType && Map.ValueTypeName)
            Map.ValueType = Storage().Types.Find(FString(Map.ValueTypeName));
    };

    for (auto& Pair : Storage().Types)
    {
        FTypeInfo& Type = Pair.second;
        for (FPropertyInfo& Property : Type.Properties)
        {
            if (Property.Array.IsArray())
            {
                ResolveArray(Property.Array);
                continue;
            }
            if (Property.Map.IsMap())
            {
                ResolveMap(Property.Map);
                continue;
            }

            if (!Property.Type && Property.TypeName)
                Property.Type = Storage().Types.Find(FString(Property.TypeName));
        }
        for (FFunctionInfo& Function : Type.Functions)
        {
            if (!Function.ReturnType && Function.ReturnTypeName)
            {
                Function.ReturnType = Storage().Types.Find(FString(Function.ReturnTypeName));
            }

            for (FParameterInfo& Parameter : Function.Parameters)
            {
                if (!Parameter.Type && Parameter.TypeName)
                {
                    Parameter.Type = Storage().Types.Find(FString(Parameter.TypeName));
                }
            }
        }
    }
}

int32_t FReflectionRegistry::CountUnresolvedProperties() const
{
    CheckReflectionRegistryThread("CountUnresolvedProperties");

    auto CountValue = [&](auto&& Self, const FPropertyValueInfo* Value) -> int32_t
    {
        if (!Value)
            return 0;
        switch (Value->Kind)
        {
        case EPropertyValueKind::Value:
            return !Value->Type && Value->TypeName ? 1 : 0;
        case EPropertyValueKind::Array:
            return Value->Array.ElementValueInfo
                ? Self(Self, Value->Array.ElementValueInfo)
                : ((!Value->Array.bElementsAreReferences && !Value->Array.ElementType) ? 1 : 0);
        case EPropertyValueKind::Map:
            return (Value->Map.KeyValueInfo
                ? Self(Self, Value->Map.KeyValueInfo)
                : ((!Value->Map.bKeysAreReferences && !Value->Map.KeyType) ? 1 : 0)) +
                (Value->Map.MappedValueInfo
                ? Self(Self, Value->Map.MappedValueInfo)
                : ((!Value->Map.bValuesAreReferences && !Value->Map.ValueType) ? 1 : 0));
        case EPropertyValueKind::EngineObjectReference:
        default:
            return 0;
        }
    };

    int32_t Count = 0;
    for (const auto& Pair : Storage().Types)
    {
        for (const FPropertyInfo& Property : Pair.second.Properties)
        {
            if (Property.Array.IsArray())
            {
                Count += Property.Array.ElementValueInfo
                    ? CountValue(CountValue, Property.Array.ElementValueInfo)
                    : ((!Property.Array.bElementsAreReferences && !Property.Array.ElementType) ? 1 : 0);
            }
            else if (Property.Map.IsMap())
            {
                Count += Property.Map.KeyValueInfo
                    ? CountValue(CountValue, Property.Map.KeyValueInfo)
                    : ((!Property.Map.bKeysAreReferences && !Property.Map.KeyType) ? 1 : 0);
                Count += Property.Map.MappedValueInfo
                    ? CountValue(CountValue, Property.Map.MappedValueInfo)
                    : ((!Property.Map.bValuesAreReferences && !Property.Map.ValueType) ? 1 : 0);
            }
            else if (!Property.Type && Property.Reference == EPropertyReference::None)
            {
                ++Count;
            }
        }
    }
    return Count;
}

int32_t FReflectionRegistry::CountUnresolvedFunctionTypes() const
{
    CheckReflectionRegistryThread("CountUnresolvedFunctionTypes");
    int32_t Count = 0;
    for (const auto& Pair : Storage().Types)
    {
        for (const FFunctionInfo& Function : Pair.second.Functions)
        {
            // A void return has no type identity to resolve; a void pointee has none either.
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
        }
    }
    return Count;
}


int32_t FReflectionRegistry::GetRegisteredTypeCount() const
{
    CheckReflectionRegistryThread("GetRegisteredTypeCount");
    return Storage().Types.Num();
}
