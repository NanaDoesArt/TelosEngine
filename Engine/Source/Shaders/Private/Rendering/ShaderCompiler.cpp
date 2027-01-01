#include "Rendering/ShaderCompiler.h"

#include "Core.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
    uint32_t NormalizeReflectedBinding(uint32_t RawBinding, uint32_t BindingShift)
    {
        return RawBinding >= BindingShift ? RawBinding - BindingShift : RawBinding;
    }

    bool HasAnyBindingShift(const FShaderBindingShifts& Shifts)
    {
        return Shifts.UniformBuffer != 0 || Shifts.Texture != 0
            || Shifts.Sampler != 0 || Shifts.Storage != 0;
    }

    struct FResolvedBindingLocation
    {
        uint32_t RegisterSpace = 0;
        uint32_t Binding = 0;
    };

    bool ResolveShiftedBindingLocation(
        uint32_t ShiftedBinding,
        const FShaderBindingShifts& Shifts,
        FResolvedBindingLocation& OutLocation)
    {
        struct FClassRange
        {
            uint32_t Shift;
            uint32_t RegisterSpace;
        };
        const FClassRange Ranges[] = {
            { Shifts.UniformBuffer, ShaderRegisterSpaces::UniformBuffer },
            { Shifts.Texture, ShaderRegisterSpaces::Texture },
            { Shifts.Sampler, ShaderRegisterSpaces::Sampler },
            { Shifts.Storage, ShaderRegisterSpaces::Storage },
        };

        bool bResolved = false;
        for (const FClassRange& Range : Ranges)
        {
            if (ShiftedBinding < Range.Shift)
                continue;
            const uint32_t LocalBinding = ShiftedBinding - Range.Shift;
            if (LocalBinding >= ShaderBindingClassStride)
                continue;

            if (bResolved)
                return false; // Overlapping engine shifts would be ambiguous.
            OutLocation.RegisterSpace = Range.RegisterSpace;
            OutLocation.Binding = LocalBinding;
            bResolved = true;
        }
        return bResolved;
    }

    bool RewriteSpirvDescriptorBindingSpaces(
        const FString& OutputPath,
        const FShaderBindingShifts& Shifts)
    {
        TArray<uint8_t> Bytes;
        if (!FFileSystem::ReadFile(
                OutputPath, Bytes, 64ull * 1024ull * 1024ull))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Could not read compiled SPIR-V for descriptor space lowering.");
            return false;
        }
        if (Bytes.Num() < 20 || (Bytes.Num() % 4) != 0)
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Compiled SPIR-V module is truncated or malformed.");
            return false;
        }

        std::vector<uint32_t> Words(
            static_cast<std::size_t>(Bytes.Num()) / sizeof(uint32_t));
        std::memcpy(Words.data(), Bytes.GetData(),
            static_cast<std::size_t>(Bytes.Num()));
        if (Words.front() != 0x07230203u)
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Compiled SPIR-V module has an unexpected header.");
            return false;
        }

        constexpr uint32_t OpDecorate = 71;
        constexpr uint32_t DecorationBinding = 33;
        constexpr uint32_t DecorationDescriptorSet = 34;

        std::unordered_map<uint32_t, uint32_t> NewBindings;
        std::unordered_map<uint32_t, uint32_t> NewSpaces;
        std::unordered_set<uint32_t> TargetsWithDescriptorSet;

        // First pass: map every decorated descriptor variable from its
        // compilation-only shifted binding to its engine (space, binding) pair.
        for (std::size_t Index = 5; Index < Words.size();)
        {
            const uint32_t Opcode = Words[Index] & 0xFFFFu;
            const uint32_t WordCount = Words[Index] >> 16;
            if (WordCount == 0 || Index + WordCount > Words.size())
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] Compiled SPIR-V module contains an invalid instruction.");
                return false;
            }

            if (Opcode == OpDecorate && WordCount >= 4)
            {
                const uint32_t Target = Words[Index + 1];
                const uint32_t Decoration = Words[Index + 2];
                if (Decoration == DecorationBinding)
                {
                    const uint32_t ShiftedBinding = Words[Index + 3];
                    FResolvedBindingLocation Location;
                    if (!ResolveShiftedBindingLocation(
                            ShiftedBinding, Shifts, Location))
                    {
                        TELOS_LOG(LogCore, Error,
                            "[Shaders] Could not lower SPIR-V binding {} into an engine register space.",
                            ShiftedBinding);
                        return false;
                    }
                    NewBindings[Target] = Location.Binding;
                    NewSpaces[Target] = Location.RegisterSpace;
                }
                else if (Decoration == DecorationDescriptorSet)
                {
                    TargetsWithDescriptorSet.insert(Target);
                }
            }
            Index += WordCount;
        }

        std::vector<uint32_t> Rewritten;
        Rewritten.reserve(Words.size() + NewBindings.size() * 4);
        Rewritten.insert(Rewritten.end(), Words.begin(), Words.begin() + 5);

        for (std::size_t Index = 5; Index < Words.size();)
        {
            const uint32_t Opcode = Words[Index] & 0xFFFFu;
            const uint32_t WordCount = Words[Index] >> 16;
            const uint32_t Target = WordCount > 1 ? Words[Index + 1] : 0;
            const uint32_t Decoration = WordCount > 2 ? Words[Index + 2] : 0;

            if (Opcode == OpDecorate && WordCount >= 4)
            {
                if (Decoration == DecorationBinding
                    && NewBindings.find(Target) != NewBindings.end())
                {
                    Rewritten.insert(Rewritten.end(),
                        Words.begin() + static_cast<std::ptrdiff_t>(Index),
                        Words.begin() + static_cast<std::ptrdiff_t>(Index + WordCount));
                    Rewritten[Rewritten.size() - 1] = NewBindings[Target];

                    // Slang normally emits DescriptorSet. If a module ever omits
                    // it, emit it alongside Binding (the target's set is fixed
                    // by the engine binding class).
                    if (TargetsWithDescriptorSet.find(Target)
                        == TargetsWithDescriptorSet.end())
                    {
                        Rewritten.push_back((4u << 16) | OpDecorate);
                        Rewritten.push_back(Target);
                        Rewritten.push_back(DecorationDescriptorSet);
                        Rewritten.push_back(NewSpaces[Target]);
                    }
                }
                else if (Decoration == DecorationDescriptorSet
                    && NewSpaces.find(Target) != NewSpaces.end())
                {
                    Rewritten.insert(Rewritten.end(),
                        Words.begin() + static_cast<std::ptrdiff_t>(Index),
                        Words.begin() + static_cast<std::ptrdiff_t>(Index + WordCount));
                    Rewritten[Rewritten.size() - 1] = NewSpaces[Target];
                }
                else
                {
                    Rewritten.insert(Rewritten.end(),
                        Words.begin() + static_cast<std::ptrdiff_t>(Index),
                        Words.begin() + static_cast<std::ptrdiff_t>(Index + WordCount));
                }
            }
            else
            {
                Rewritten.insert(Rewritten.end(),
                    Words.begin() + static_cast<std::ptrdiff_t>(Index),
                    Words.begin() + static_cast<std::ptrdiff_t>(Index + WordCount));
            }
            Index += WordCount;
        }

        TArray<uint8_t> NewBytes;
        NewBytes.SetNum(static_cast<int32_t>(Rewritten.size() * sizeof(uint32_t)));
        std::memcpy(NewBytes.GetData(), Rewritten.data(),
            Rewritten.size() * sizeof(uint32_t));
        if (!FFileSystem::WriteFileAtomically(OutputPath, NewBytes))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Could not write SPIR-V with lowered descriptor spaces.");
            return false;
        }
        return true;
    }

    // Slang's DXIL/DXBC backends emit HLSL register classes (b/t/s/u) in
    // register space 0 unless the source explicitly requests a space. Engine
    // pipeline layouts assign one space per class (ShaderRegisterSpaces).
    // Slang does not provide an option that maps implicit classes to register
    // spaces for Direct3D targets, so lower the generated HLSL to explicit
    // spaces before assembling the final Direct3D bytecode.
    bool RewriteGeneratedHlslRegisterSpaces(const FString& HlslPath)
    {
        TArray<uint8_t> Bytes;
        if (!FFileSystem::ReadFile(
                HlslPath, Bytes, 64ull * 1024ull * 1024ull))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Could not read generated HLSL for descriptor space lowering.");
            return false;
        }
        const std::string Text(
            reinterpret_cast<const char*>(Bytes.GetData()),
            static_cast<std::size_t>(Bytes.Num()));

        // The generated pragma is ignored by Slang's HLSL frontend; the final
        // compilation receives the matrix layout explicitly instead.
        std::string Filtered;
        Filtered.reserve(Text.size());
        for (std::size_t LineStart = 0; LineStart < Text.size();)
        {
            const std::size_t LineEnd = Text.find('\n', LineStart);
            const std::size_t WrapEnd =
                LineEnd == std::string::npos ? Text.size() : LineEnd + 1;
            std::size_t FirstNonSpace = LineStart;
            while (FirstNonSpace < WrapEnd
                && (Text[FirstNonSpace] == ' ' || Text[FirstNonSpace] == '\t'))
                ++FirstNonSpace;
            const bool bMatrixPragma =
                Text.compare(FirstNonSpace, 19, "#pragma pack_matrix") == 0;
            if (!bMatrixPragma)
                Filtered.append(Text, LineStart, WrapEnd - LineStart);
            LineStart = WrapEnd;
        }

        // Slang's HLSL frontend synthesizes a type named
        // SLANG_ParameterGroup_<cbuffer> for each cbuffer, which collides with
        // the helper structs Slang itself emits around cbuffer bodies. Rename
        // the generated helper type before feeding the HLSL back to Slang.
        const std::string ParameterGroupPrefix = "SLANG_ParameterGroup_";
        const std::string SanitizedParameterGroupPrefix = "TelosParameterGroup_";
        std::string Sanitized;
        Sanitized.reserve(Filtered.size());
        for (std::size_t Index = 0; Index < Filtered.size();)
        {
            if (Filtered.compare(Index, ParameterGroupPrefix.size(),
                    ParameterGroupPrefix) == 0)
            {
                Sanitized.append(SanitizedParameterGroupPrefix);
                Index += ParameterGroupPrefix.size();
            }
            else
            {
                Sanitized.push_back(Filtered[Index++]);
            }
        }

        const auto SpaceForClass = [](char RegisterClass, uint32_t& OutSpace)
        {
            switch (RegisterClass)
            {
            case 'b': OutSpace = ShaderRegisterSpaces::UniformBuffer; return true;
            case 't': OutSpace = ShaderRegisterSpaces::Texture; return true;
            case 's': OutSpace = ShaderRegisterSpaces::Sampler; return true;
            case 'u': OutSpace = ShaderRegisterSpaces::Storage; return true;
            default: return false;
            }
        };
        const auto IsIdentifierCharacter = [](char Character)
        {
            return std::isalnum(static_cast<unsigned char>(Character)) != 0
                || Character == '_';
        };

        uint32_t RemappedBindingCount = 0;
        std::string Rewritten;
        Rewritten.reserve(Sanitized.size() + 64);
        for (std::size_t Index = 0; Index < Sanitized.size();)
        {
            const bool bRegisterToken =
                Sanitized.compare(Index, 8, "register") == 0
                && (Index == 0 || !IsIdentifierCharacter(Sanitized[Index - 1]))
                && (Index + 8 >= Sanitized.size()
                    || !IsIdentifierCharacter(Sanitized[Index + 8]));
            if (bRegisterToken)
            {
                std::size_t OpenParen = Index + 8;
                while (OpenParen < Sanitized.size()
                    && (Sanitized[OpenParen] == ' ' || Sanitized[OpenParen] == '\t'))
                    ++OpenParen;
                if (OpenParen < Sanitized.size() && Sanitized[OpenParen] == '(')
                {
                    const std::size_t CloseParen = Sanitized.find(')', OpenParen + 1);
                    if (CloseParen != std::string::npos)
                    {
                        std::size_t Cursor = OpenParen + 1;
                        while (Cursor < CloseParen && Sanitized[Cursor] == ' ')
                            ++Cursor;
                        const char RegisterClass = Cursor < CloseParen
                            ? static_cast<char>(std::tolower(
                                static_cast<unsigned char>(Sanitized[Cursor])))
                            : '\0';
                        uint32_t RegisterSpace = 0;
                        if (SpaceForClass(RegisterClass, RegisterSpace))
                        {
                            ++Cursor;
                            const std::size_t DigitStart = Cursor;
                            while (Cursor < CloseParen
                                && std::isdigit(static_cast<unsigned char>(
                                    Sanitized[Cursor])) != 0)
                                ++Cursor;
                            if (Cursor > DigitStart)
                            {
                                const std::string RegisterIndex =
                                    Sanitized.substr(DigitStart, Cursor - DigitStart);
                                TELOS_LOG(LogCore, Info,
                                    "[Shaders] DXIL HLSL binding register({}{}) lowered to space{}.",
                                    RegisterClass, RegisterIndex.c_str(), RegisterSpace);
                                ++RemappedBindingCount;
                                std::size_t Tail = Cursor;
                                while (Tail < CloseParen && Sanitized[Tail] == ' ')
                                    ++Tail;
                                const bool bOnlyOptionalSpace =
                                    Tail == CloseParen
                                    || Sanitized[Tail] == ',';
                                if (bOnlyOptionalSpace)
                                {
                                    Rewritten.append("register(");
                                    Rewritten.push_back(RegisterClass);
                                    Rewritten.append(RegisterIndex);
                                    Rewritten.append(", space");
                                    Rewritten.append(std::to_string(RegisterSpace));
                                    Rewritten.push_back(')');
                                    Index = CloseParen + 1;
                                    continue;
                                }
                            }
                        }
                    }
                }
            }
            Rewritten.push_back(Sanitized[Index++]);
        }

        TELOS_LOG(LogCore, Info,
            "[Shaders] DXIL HLSL descriptor-space lowering remapped {} register annotations.",
            RemappedBindingCount);

        TArray<uint8_t> NewBytes;
        NewBytes.SetNum(static_cast<int32_t>(Rewritten.size()));
        std::memcpy(NewBytes.GetData(), Rewritten.data(), Rewritten.size());
        if (!FFileSystem::WriteFileAtomically(HlslPath, NewBytes))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Could not write generated HLSL with lowered descriptor spaces.");
            return false;
        }
        return true;
    }

    struct FJsonValue
    {
        enum class EKind { Null, Boolean, Number, String, Object, Array } Kind = EKind::Null;
        std::string Text;
        std::vector<std::pair<std::string, FJsonValue>> Members;
        std::vector<FJsonValue> Elements;

        const FJsonValue* Find(const char* Key) const
        {
            for (const auto& Member : Members)
                if (Member.first == Key) return &Member.second;
            return nullptr;
        }

        const FJsonValue* At(size_t Index) const
        {
            return Index < Elements.size() ? &Elements[Index] : nullptr;
        }
    };

    class FJsonParser
    {
    public:
        explicit FJsonParser(const std::string& InText) : Text(InText) {}

        bool Parse(FJsonValue& OutValue)
        {
            Position = 0;
            return ParseValue(OutValue) && SkipWhitespace() && Position == Text.size();
        }

    private:
        bool SkipWhitespace()
        {
            while (Position < Text.size()
                && (Text[Position] == ' ' || Text[Position] == '\t'
                    || Text[Position] == '\r' || Text[Position] == '\n'))
                ++Position;
            return true;
        }

        bool ParseString(std::string& Out)
        {
            if (Position >= Text.size() || Text[Position++] != '"') return false;
            Out.clear();
            while (Position < Text.size())
            {
                char Ch = Text[Position++];
                if (Ch == '"') return true;
                if (Ch != '\\')
                {
                    Out.push_back(Ch);
                    continue;
                }
                if (Position >= Text.size()) return false;
                Ch = Text[Position++];
                switch (Ch)
                {
                case '"': case '\\': case '/': Out.push_back(Ch); break;
                case 'b': Out.push_back('\b'); break;
                case 'f': Out.push_back('\f'); break;
                case 'n': Out.push_back('\n'); break;
                case 'r': Out.push_back('\r'); break;
                case 't': Out.push_back('\t'); break;
                case 'u':
                    if (Position + 4 > Text.size()) return false;
                    Position += 4;
                    Out.push_back('?');
                    break;
                default: return false;
                }
            }
            return false;
        }

        bool ParseValue(FJsonValue& Out)
        {
            SkipWhitespace();
            if (Position >= Text.size()) return false;
            const char Ch = Text[Position];
            if (Ch == '{')
            {
                ++Position;
                Out.Kind = FJsonValue::EKind::Object;
                SkipWhitespace();
                if (Position < Text.size() && Text[Position] == '}') { ++Position; return true; }
                for (;;)
                {
                    SkipWhitespace();
                    std::string Key;
                    if (!ParseString(Key)) return false;
                    SkipWhitespace();
                    if (Position >= Text.size() || Text[Position++] != ':') return false;
                    FJsonValue Value;
                    if (!ParseValue(Value)) return false;
                    Out.Members.emplace_back(std::move(Key), std::move(Value));
                    SkipWhitespace();
                    if (Position >= Text.size()) return false;
                    if (Text[Position] == '}') { ++Position; return true; }
                    if (Text[Position++] != ',') return false;
                }
            }
            if (Ch == '[')
            {
                ++Position;
                Out.Kind = FJsonValue::EKind::Array;
                SkipWhitespace();
                if (Position < Text.size() && Text[Position] == ']') { ++Position; return true; }
                for (;;)
                {
                    FJsonValue Value;
                    if (!ParseValue(Value)) return false;
                    Out.Elements.emplace_back(std::move(Value));
                    SkipWhitespace();
                    if (Position >= Text.size()) return false;
                    if (Text[Position] == ']') { ++Position; return true; }
                    if (Text[Position++] != ',') return false;
                }
            }
            if (Ch == '"')
            {
                Out.Kind = FJsonValue::EKind::String;
                return ParseString(Out.Text);
            }
            const size_t Start = Position;
            while (Position < Text.size() && Text[Position] != ','
                && Text[Position] != ']' && Text[Position] != '}'
                && Text[Position] != ' ' && Text[Position] != '\r'
                && Text[Position] != '\n' && Text[Position] != '\t')
                ++Position;
            if (Start == Position) return false;
            Out.Text = Text.substr(Start, Position - Start);
            if (Out.Text == "null") Out.Kind = FJsonValue::EKind::Null;
            else if (Out.Text == "true" || Out.Text == "false") Out.Kind = FJsonValue::EKind::Boolean;
            else Out.Kind = FJsonValue::EKind::Number;
            return true;
        }

        const std::string& Text;
        size_t Position = 0;
    };

    const std::string* GetString(const FJsonValue* Value)
    {
        return Value && Value->Kind == FJsonValue::EKind::String ? &Value->Text : nullptr;
    }

    uint32_t GetUnsigned(const FJsonValue* Value, uint32_t Default = 0)
    {
        if (!Value || Value->Kind != FJsonValue::EKind::Number) return Default;
        try { return static_cast<uint32_t>(std::stoul(Value->Text)); }
        catch (...) { return Default; }
    }

    bool IsJsonTrue(const FJsonValue* Value)
    {
        return Value
            && Value->Kind == FJsonValue::EKind::Boolean
            && Value->Text == "true";
    }

    EShaderParameterAccess ParseAccess(const std::string* Access)
    {
        if (!Access) return EShaderParameterAccess::None;
        if (*Access == "read" || *Access == "readOnly" || *Access == "readonly")
            return EShaderParameterAccess::ReadOnly;
        if (*Access == "write" || *Access == "writeOnly" || *Access == "writeonly")
            return EShaderParameterAccess::WriteOnly;
        if (*Access == "readWrite" || *Access == "readwrite")
            return EShaderParameterAccess::ReadWrite;
        return EShaderParameterAccess::None;
    }

    struct FReflectedType
    {
        EShaderParameterValueType ValueType = EShaderParameterValueType::Unknown;
        EShaderScalarType ScalarType = EShaderScalarType::Unknown;
        EShaderParameterAccess Access = EShaderParameterAccess::None;
        EShaderResourceDimension Dimension = EShaderResourceDimension::Unknown;
        uint32_t ElementStride = 0;
        uint8_t ComponentCount = 1;
        uint8_t RowCount = 1;
        uint8_t ColumnCount = 1;
        uint16_t ArrayCount = 1;
        std::string TypeName;
        const FJsonValue* Fields = nullptr;
    };

    uint32_t GetReflectedTypeByteSize(const FJsonValue* Type)
    {
        if (!Type || Type->Kind != FJsonValue::EKind::Object)
            return 0;

        const uint32_t ExplicitSize = GetUnsigned(Type->Find("size"));
        if (ExplicitSize != 0)
            return ExplicitSize;

        const std::string* Kind = GetString(Type->Find("kind"));
        if (!Kind)
            return 0;

        if (*Kind == "scalar")
        {
            const std::string* Scalar = GetString(Type->Find("scalarType"));
            if (!Scalar)
                return 0;
            if (Scalar->find("64") != std::string::npos)
                return 8;
            if (Scalar->find("16") != std::string::npos)
                return 2;
            if (Scalar->find("8") != std::string::npos)
                return 1;
            return 4;
        }

        if (*Kind == "vector")
        {
            const uint32_t ElementSize = GetReflectedTypeByteSize(Type->Find("elementType"));
            const uint32_t ComponentCount = GetUnsigned(Type->Find("elementCount"), 1);
            const uint64_t Size = static_cast<uint64_t>(ElementSize) * ComponentCount;
            return Size <= UINT32_MAX ? static_cast<uint32_t>(Size) : 0;
        }

        if (*Kind == "matrix")
        {
            const uint32_t ElementSize = GetReflectedTypeByteSize(Type->Find("elementType"));
            const uint32_t Rows = GetUnsigned(Type->Find("rowCount"), 1);
            const uint32_t Columns = GetUnsigned(Type->Find("columnCount"), 1);
            const uint64_t Size = static_cast<uint64_t>(ElementSize) * Rows * Columns;
            return Size <= UINT32_MAX ? static_cast<uint32_t>(Size) : 0;
        }

        if (*Kind == "array")
        {
            const uint32_t ElementSize = GetReflectedTypeByteSize(Type->Find("elementType"));
            const uint32_t ElementCount = GetUnsigned(Type->Find("elementCount"), 1);
            const uint64_t Size = static_cast<uint64_t>(ElementSize) * ElementCount;
            return Size <= UINT32_MAX ? static_cast<uint32_t>(Size) : 0;
        }

        if (*Kind == "struct")
        {
            const FJsonValue* Fields = Type->Find("fields");
            if (!Fields || Fields->Kind != FJsonValue::EKind::Array)
                return 0;

            uint64_t EndOffset = 0;
            for (const FJsonValue& Field : Fields->Elements)
            {
                const FJsonValue* Binding = Field.Find("binding");
                const uint32_t Offset = Binding
                    ? GetUnsigned(Binding->Find("offset"), static_cast<uint32_t>(EndOffset))
                    : static_cast<uint32_t>(EndOffset);
                uint32_t FieldSize = Binding
                    ? GetUnsigned(Binding->Find("size")) : 0;
                if (FieldSize == 0)
                    FieldSize = GetReflectedTypeByteSize(Field.Find("type"));
                const uint64_t FieldEnd = static_cast<uint64_t>(Offset) + FieldSize;
                EndOffset = std::max(EndOffset, FieldEnd);
            }

            // Structured-buffer element strides are byte-aligned. Slang's
            // explicit size is preferred above; this fallback covers reflected
            // structs whose fields expose offsets and sizes but no aggregate size.
            EndOffset = (EndOffset + 3u) & ~uint64_t(3u);
            return EndOffset <= UINT32_MAX ? static_cast<uint32_t>(EndOffset) : 0;
        }

        if (*Kind == "resource")
        {
            const FJsonValue* ElementType = Type->Find("resultType");
            if (!ElementType)
                ElementType = Type->Find("elementType");
            return GetReflectedTypeByteSize(ElementType);
        }

        return 0;
    }

    FReflectedType ParseReflectedType(const FJsonValue* Type)
    {
        FReflectedType Result;
        if (!Type || Type->Kind != FJsonValue::EKind::Object)
            return Result;

        const std::string* Kind = GetString(Type->Find("kind"));
        if (!Kind)
            return Result;

        if (*Kind == "array")
        {
            FReflectedType Element = ParseReflectedType(Type->Find("elementType"));
            const uint32_t Count = GetUnsigned(Type->Find("elementCount"), 1);
            Element.ArrayCount = static_cast<uint16_t>(Count > 65535 ? 65535 : (Count ? Count : 1));
            return Element;
        }

        if (*Kind == "constantBuffer")
        {
            const FJsonValue* ElementType = Type->Find("elementType");
            Result.ValueType = EShaderParameterValueType::Unknown;
            if (ElementType)
            {
                FReflectedType Inner = ParseReflectedType(ElementType);
                Result.TypeName = Inner.TypeName;
                Result.Fields = Inner.Fields;
            }
            return Result;
        }

        if (*Kind == "struct")
        {
            if (const std::string* Name = GetString(Type->Find("name")))
                Result.TypeName = *Name;
            Result.Fields = Type->Find("fields");
            return Result;
        }

        if (*Kind == "resource")
        {
            const std::string* Shape = GetString(Type->Find("baseShape"));
            if (const std::string* ResourceName = GetString(Type->Find("name")))
                Result.TypeName = *ResourceName;

            // Slang versions and target frontends differ in the capitalization
            // used for resource base shapes (for example structuredBuffer vs
            // StructuredBuffer). Normalize before classifying the resource.
            std::string NormalizedShape = Shape ? *Shape : Result.TypeName;
            std::transform(NormalizedShape.begin(), NormalizedShape.end(),
                NormalizedShape.begin(), [](unsigned char Character)
                {
                    return static_cast<char>(std::tolower(Character));
                });
            const bool bTexture = NormalizedShape.find("texture") == 0;
            Result.ValueType = bTexture
                ? EShaderParameterValueType::Texture
                : EShaderParameterValueType::Storage;

            // Slang reflection reports the base resource shape separately from
            // array and multisample flags (for example, texture2D + array=true).
            // Preserve those flags when converting it to RenderCore's canonical
            // resource dimension so material validation sees the real resource type.
            const bool bArray = IsJsonTrue(Type->Find("array"));
            const bool bMultisample = IsJsonTrue(Type->Find("multisample"));
            if (NormalizedShape == "texture1d" && !bArray && !bMultisample)
                Result.Dimension = EShaderResourceDimension::Texture1D;
            else if (NormalizedShape == "texture2d")
            {
                if (bMultisample)
                    Result.Dimension = bArray
                        ? EShaderResourceDimension::Texture2DMSArray
                        : EShaderResourceDimension::Texture2DMS;
                else
                    Result.Dimension = bArray
                        ? EShaderResourceDimension::Texture2DArray
                        : EShaderResourceDimension::Texture2D;
            }
            else if (NormalizedShape == "texture3d" && !bArray && !bMultisample)
                Result.Dimension = EShaderResourceDimension::Texture3D;
            else if (NormalizedShape == "texturecube" && !bMultisample)
                Result.Dimension = bArray
                    ? EShaderResourceDimension::TextureCubeArray
                    : EShaderResourceDimension::TextureCube;
            else if (NormalizedShape == "texturebuffer")
                Result.Dimension = EShaderResourceDimension::TypedBuffer;
            else if (NormalizedShape.find("structuredbuffer") != std::string::npos)
                Result.Dimension = EShaderResourceDimension::StructuredBuffer;
            else if (NormalizedShape.find("byteaddressbuffer") != std::string::npos)
                Result.Dimension = EShaderResourceDimension::ByteAddressBuffer;
            else if (!bTexture && NormalizedShape.find("buffer") != std::string::npos)
                Result.Dimension = EShaderResourceDimension::TypedBuffer;

            if (const std::string* Access = GetString(Type->Find("access")))
                Result.Access = ParseAccess(Access);

            const FJsonValue* ElementType = Type->Find("resultType");
            if (!ElementType)
                ElementType = Type->Find("elementType");
            if (ElementType)
            {
                const FReflectedType Element = ParseReflectedType(ElementType);
                Result.ScalarType = Element.ScalarType;
                Result.ComponentCount = Element.ComponentCount;
                Result.RowCount = Element.RowCount;
                Result.ColumnCount = Element.ColumnCount;
                if (Result.Dimension == EShaderResourceDimension::StructuredBuffer)
                    Result.ElementStride = GetReflectedTypeByteSize(ElementType);
            }
            return Result;
        }

        if (*Kind == "samplerState")
        {
            Result.ValueType = EShaderParameterValueType::Sampler;
            return Result;
        }

        if (*Kind == "vector")
        {
            FReflectedType Element = ParseReflectedType(Type->Find("elementType"));
            const uint32_t Count = GetUnsigned(Type->Find("elementCount"), 1);
            Result.ScalarType = Element.ScalarType;
            Result.ComponentCount = static_cast<uint8_t>(Count == 0 ? 1 : (Count > 4 ? 4 : Count));
            Result.ValueType = Result.ComponentCount > 1
                ? EShaderParameterValueType::Vector
                : EShaderParameterValueType::Scalar;
            return Result;
        }

        if (*Kind == "matrix")
        {
            FReflectedType Element = ParseReflectedType(Type->Find("elementType"));
            const uint32_t Rows = GetUnsigned(Type->Find("rowCount"), 4);
            const uint32_t Columns = GetUnsigned(Type->Find("columnCount"), 4);
            Result.ScalarType = Element.ScalarType;
            Result.RowCount = static_cast<uint8_t>(Rows == 0 ? 1 : Rows);
            Result.ColumnCount = static_cast<uint8_t>(Columns == 0 ? 1 : Columns);
            Result.ComponentCount = Result.ColumnCount;
            Result.ValueType = EShaderParameterValueType::Matrix;
            return Result;
        }

        if (*Kind == "scalar")
        {
            const std::string* Scalar = GetString(Type->Find("scalarType"));
            if (Scalar)
            {
                if (*Scalar == "float64") Result.ScalarType = EShaderScalarType::Double;
                else if (Scalar->find("float") == 0 || Scalar->find("bfloat") == 0) Result.ScalarType = EShaderScalarType::Float;
                else if (*Scalar == "bool") Result.ScalarType = EShaderScalarType::Bool;
                else if (Scalar->find("uint") == 0) Result.ScalarType = EShaderScalarType::UInt;
                else if (Scalar->find("int") == 0) Result.ScalarType = EShaderScalarType::Int;
            }
            Result.ComponentCount = 1;
            Result.ValueType = EShaderParameterValueType::Scalar;
            return Result;
        }

        return Result;
    }

    void ReflectParameter(
        const FJsonValue& Parameter,
        FShaderStageInterface& Interface,
        bool bOutput)
    {
        const FJsonValue* Type = Parameter.Find("type");
        const FJsonValue* Binding = Parameter.Find("binding");
        if (!Binding)
        {
            const FJsonValue* Bindings = Parameter.Find("bindings");
            Binding = Bindings ? Bindings->At(0) : nullptr;
        }

        const std::string* BindingKind = Binding ? GetString(Binding->Find("kind")) : nullptr;
        const std::string* Semantic = GetString(Parameter.Find("semanticName"));
        const std::string* Name = GetString(Parameter.Find("name"));
        const bool bHasVaryingBinding = BindingKind
            && (*BindingKind == "varyingInput" || *BindingKind == "varyingOutput");

        const FJsonValue* Fields = Type ? Type->Find("fields") : nullptr;
        const bool bHasStructFields = Fields && Fields->Kind == FJsonValue::EKind::Array;

        if (bHasVaryingBinding || Semantic)
        {
            const FReflectedType ParsedType = ParseReflectedType(Type);
            FShaderInterfaceVariable Variable;
            if (Name) Variable.Name = FString(Name->c_str());
            if (Semantic) Variable.Semantic = FString(Semantic->c_str());
            Variable.SemanticIndex = GetUnsigned(Parameter.Find("semanticIndex"));
            Variable.Location = Binding ? GetUnsigned(Binding->Find("index")) : 0;
            Variable.ScalarType = ParsedType.ScalarType;
            Variable.ComponentCount = ParsedType.ComponentCount;
            Variable.RowCount = ParsedType.RowCount;
            Variable.ColumnCount = ParsedType.ColumnCount;
            Variable.ArrayCount = ParsedType.ArrayCount;
            Variable.bSystemValue = Semantic && Semantic->size() >= 3
                && std::toupper(static_cast<unsigned char>((*Semantic)[0])) == 'S'
                && std::toupper(static_cast<unsigned char>((*Semantic)[1])) == 'V'
                && (*Semantic)[2] == '_';
            if ((bHasVaryingBinding || Variable.bSystemValue)
                && (!bHasStructFields || Semantic))
            {
                const bool bIsOutput = bOutput
                    || (BindingKind && *BindingKind == "varyingOutput");
                (bIsOutput ? Interface.Outputs : Interface.Inputs).Add(Variable);
            }
        }

        if (!bHasStructFields) return;
        for (const FJsonValue& Field : Fields->Elements)
            ReflectParameter(Field, Interface, bOutput);
    }

    void ReflectUniformField(
        const FJsonValue& Field,
        uint32_t RegisterSpace,
        uint32_t BindingIndex,
        const FString& BufferName,
        bool bContainerUsed,
        FShaderStageReflection& Reflection)
    {
        const FJsonValue* Type = Field.Find("type");
        const FReflectedType ParsedType = ParseReflectedType(Type);
        const std::string* Name = GetString(Field.Find("name"));
        if (!Name)
            return;

        if (ParsedType.ValueType == EShaderParameterValueType::Unknown
            && ParsedType.Fields && ParsedType.Fields->Kind == FJsonValue::EKind::Array)
        {
            // Nested structs in a constant buffer are flattened into individual
            // members; renderer-facing uniform names remain leaf names.
            for (const FJsonValue& Nested : ParsedType.Fields->Elements)
                ReflectUniformField(
                    Nested, RegisterSpace, BindingIndex, BufferName, bContainerUsed, Reflection);
            return;
        }

        if (ParsedType.ValueType == EShaderParameterValueType::Unknown
            || ParsedType.ValueType == EShaderParameterValueType::Texture
            || ParsedType.ValueType == EShaderParameterValueType::Sampler
            || ParsedType.ValueType == EShaderParameterValueType::Storage)
            return;

        const FJsonValue* Binding = Field.Find("binding");
        FShaderStageParameter Parameter;
        Parameter.Name = FString(Name->c_str());
        Parameter.BufferName = BufferName;
        Parameter.TypeName = FString(ParsedType.TypeName.c_str());
        Parameter.Kind = EShaderParameterKind::Uniform;
        Parameter.ValueType = ParsedType.ValueType;
        Parameter.ScalarType = ParsedType.ScalarType;
        Parameter.ComponentCount = ParsedType.ComponentCount;
        Parameter.RowCount = ParsedType.RowCount;
        Parameter.ColumnCount = ParsedType.ColumnCount;
        Parameter.ArrayCount = ParsedType.ArrayCount;
        Parameter.Offset = Binding ? GetUnsigned(Binding->Find("offset")) : 0;
        Parameter.Size = Binding ? GetUnsigned(Binding->Find("size")) : 0;
        if (Parameter.ArrayCount > 1)
        {
            // Some reflection targets report an array member's element size
            // rather than its complete cbuffer footprint. Recover the array
            // extent when the reported size is zero, per-element, or otherwise
            // inconsistent with the reflected array count.
            const FJsonValue* ElementType = Type ? Type->Find("elementType") : nullptr;
            const uint32_t ElementSize = GetReflectedTypeByteSize(ElementType);
            const uint64_t ArraySize =
                static_cast<uint64_t>(ElementSize) * Parameter.ArrayCount;
            const bool bSizeLooksLikeElement =
                ElementSize > 0 && Parameter.Size == ElementSize;
            const bool bSizeIsInvalid =
                Parameter.Size == 0 || Parameter.Size % Parameter.ArrayCount != 0;
            if ((bSizeLooksLikeElement || bSizeIsInvalid)
                && ElementSize > 0 && ArraySize <= UINT32_MAX)
            {
                Parameter.Size = static_cast<uint32_t>(ArraySize);
            }
        }
        Parameter.RegisterSpace = RegisterSpace;
        Parameter.BindingIndex = BindingIndex;
        Parameter.BindingSlot = BindingIndex;
        Parameter.bUsed = bContainerUsed;
        Reflection.Parameters.Add(Parameter);
    }

    bool ReadShaderReflectionBytes(
        const TArray<uint8_t>& ReflectionBytes,
        EShaderStage Stage,
        const FString& EntryPoint,
        const FShaderBindingShifts& Shifts,
        FShaderStageReflection& OutReflection)
    {
        if (ReflectionBytes.IsEmpty())
            return false;
        const std::string ReflectionText(
            reinterpret_cast<const char*>(ReflectionBytes.GetData()),
            static_cast<std::size_t>(ReflectionBytes.Num()));
        FJsonValue Root;
        FJsonParser Parser(ReflectionText);
        if (!Parser.Parse(Root)) return false;

        const FJsonValue* EntryPoints = Root.Find("entryPoints");
        if (!EntryPoints || EntryPoints->Kind != FJsonValue::EKind::Array) return false;
        const char* ExpectedStage = Stage == EShaderStage::Vertex ? "vertex"
            : Stage == EShaderStage::Fragment ? "fragment" : "compute";
        const FJsonValue* Selected = nullptr;
        for (const FJsonValue& Entry : EntryPoints->Elements)
        {
            const std::string* EntryStage = GetString(Entry.Find("stage"));
            const std::string* EntryName = GetString(Entry.Find("name"));
            if (EntryStage && EntryName && *EntryStage == ExpectedStage
                && *EntryName == EntryPoint.CStr())
            {
                Selected = &Entry;
                break;
            }
        }
        if (!Selected) return false;

        const FJsonValue* Scope = Selected->Find("scope");
        const FJsonValue* Parameters = Scope ? Scope->Find("parameters") : nullptr;
        if (Parameters && Parameters->Kind == FJsonValue::EKind::Array)
            for (const FJsonValue& Parameter : Parameters->Elements)
                ReflectParameter(Parameter, OutReflection.Interface, false);

        const FJsonValue* Result = Selected->Find("result");
        if (Result) ReflectParameter(*Result, OutReflection.Interface, true);

        if (const FJsonValue* ThreadGroup = Selected->Find("threadGroupSize"))
        {
            if (ThreadGroup->Kind == FJsonValue::EKind::Array)
            {
                for (size_t Index = 0; Index < 3; ++Index)
                    OutReflection.ThreadGroupSize[Index] =
                        GetUnsigned(ThreadGroup->At(Index), 1);
            }
        }

        // The entry-point bindings list marks which globals are live in this
        // stage. When the list is present, globals omitted from it are unused;
        // only fall back to all global parameters when the metadata is absent.
        std::vector<std::pair<std::string, bool>> UsedBindings;
        bool bHasEntryPointBindingMetadata = false;
        if (const FJsonValue* Bindings = Selected->Find("bindings"))
        {
            if (Bindings->Kind == FJsonValue::EKind::Array)
            {
                bHasEntryPointBindingMetadata = true;
                for (const FJsonValue& Binding : Bindings->Elements)
                {
                    const std::string* Name = GetString(Binding.Find("name"));
                    if (!Name) continue;
                    const FJsonValue* BindingInfo = Binding.Find("binding");
                    const uint32_t Used = BindingInfo
                        ? GetUnsigned(BindingInfo->Find("used"), 1)
                        : 1;
                    UsedBindings.emplace_back(*Name, Used != 0);
                }
            }
        }

        const FJsonValue* GlobalParameters = Root.Find("parameters");
        if (!GlobalParameters || GlobalParameters->Kind != FJsonValue::EKind::Array)
        {
            const FJsonValue* GlobalScope = Root.Find("globalScope");
            GlobalParameters = GlobalScope ? GlobalScope->Find("parameters") : nullptr;
        }
        if (!GlobalParameters || GlobalParameters->Kind != FJsonValue::EKind::Array)
            return true;

        // Binding slots for sampled textures and their samplers share an ordinal
        // namespace so a renderer can bind the pair through one stage. Storage
        // resources receive distinct slots after that shared namespace.
        uint32_t SampledTextureOrdinal = 0;
        uint32_t SamplerOrdinal = 0;
        uint32_t StorageSlot = 0;

        for (const FJsonValue& Parameter : GlobalParameters->Elements)
        {
            const FJsonValue* Binding = Parameter.Find("binding");
            const std::string* BindingKind = Binding ? GetString(Binding->Find("kind")) : nullptr;
            const std::string* Name = GetString(Parameter.Find("name"));
            if (!BindingKind || !Name)
                continue;

            bool bUsed = !bHasEntryPointBindingMetadata;
            for (const auto& UsedBinding : UsedBindings)
            {
                if (UsedBinding.first == *Name)
                {
                    bUsed = UsedBinding.second;
                    break;
                }
            }

            const FJsonValue* Type = Parameter.Find("type");
            const std::string* TypeKind = Type ? GetString(Type->Find("kind")) : nullptr;
            const FReflectedType ParsedType = ParseReflectedType(Type);
            FShaderStageParameter Base;
            Base.Name = FString(Name->c_str());
            Base.BufferName = Base.Name;
            Base.TypeName = FString(ParsedType.TypeName.c_str());
            const uint32_t ReflectedBinding = GetUnsigned(Binding->Find("index"));
            Base.BindingIndex = ReflectedBinding;
            Base.BindingSlot = ReflectedBinding;
            Base.ArrayCount = ParsedType.ArrayCount;
            Base.Access = ParsedType.Access;
            Base.Dimension = ParsedType.Dimension;
            Base.ElementStride = ParsedType.ElementStride;
            Base.bUsed = bUsed;

            // Engine binding model: reflection exposes the logical (register
            // space, binding) pair after undoing Slang's compilation-only class
            // shifts. The engine owns space assignment so every target produces
            // the same RHI layout metadata.
            const auto AssignEngineBinding = [&](
                EShaderParameterKind Kind, uint32_t RegisterSpace, uint32_t BindingShift)
            {
                Base.Kind = Kind;
                Base.RegisterSpace = RegisterSpace;
                Base.BindingIndex = NormalizeReflectedBinding(ReflectedBinding, BindingShift);
                Base.BindingSlot = Base.BindingIndex;
            };

            // GLSL reflection reports descriptor-table slots instead of semantic
            // binding kinds. Infer the logical binding kind from the reflected
            // type and resource access metadata.
            std::string LogicalKind = *BindingKind;
            if (LogicalKind == "descriptorTableSlot")
            {
                if (TypeKind && *TypeKind == "constantBuffer")
                    LogicalKind = "constantBuffer";
                else if (TypeKind && *TypeKind == "samplerState")
                    LogicalKind = "samplerState";
                else if (TypeKind && *TypeKind == "resource")
                {
                    const bool bWritable = ParsedType.Access == EShaderParameterAccess::WriteOnly
                        || ParsedType.Access == EShaderParameterAccess::ReadWrite;
                    LogicalKind = bWritable ? "unorderedAccess" : "shaderResource";
                }
            }

            if (LogicalKind == "constantBuffer")
            {
                AssignEngineBinding(
                    EShaderParameterKind::UniformBuffer,
                    ShaderRegisterSpaces::UniformBuffer,
                    Shifts.UniformBuffer);
                Base.ValueType = EShaderParameterValueType::Unknown;
                Base.Access = EShaderParameterAccess::None;
                OutReflection.Parameters.Add(Base);
                if (bUsed && ParsedType.Fields && ParsedType.Fields->Kind == FJsonValue::EKind::Array)
                {
                    for (const FJsonValue& Field : ParsedType.Fields->Elements)
                    {
                        ReflectUniformField(
                            Field, Base.RegisterSpace, Base.BindingIndex,
                            Base.Name, bUsed, OutReflection);
                    }
                }
                continue;
            }

            if (LogicalKind == "shaderResource")
            {
                const bool bTexture = ParsedType.ValueType == EShaderParameterValueType::Texture;
                // HLSL SRVs (t-registers) share one descriptor-register
                // namespace, whether the resource is a texture or a read-only
                // structured/typed/byte-address buffer.
                AssignEngineBinding(
                    bTexture ? EShaderParameterKind::Texture : EShaderParameterKind::StorageBuffer,
                    ShaderRegisterSpaces::Texture,
                    Shifts.Texture);
                Base.ValueType = bTexture ? EShaderParameterValueType::Texture : EShaderParameterValueType::Storage;
                Base.Access = ParsedType.Access != EShaderParameterAccess::None
                    ? ParsedType.Access
                    : EShaderParameterAccess::ReadOnly;
                if (bTexture)
                    Base.BindingSlot = SampledTextureOrdinal++;
                OutReflection.Parameters.Add(Base);
                continue;
            }

            if (LogicalKind == "unorderedAccess")
            {
                const bool bTexture = ParsedType.ValueType == EShaderParameterValueType::Texture;
                // HLSL UAVs (u-registers) occupy the storage descriptor space.
                AssignEngineBinding(
                    bTexture ? EShaderParameterKind::StorageTexture : EShaderParameterKind::StorageBuffer,
                    ShaderRegisterSpaces::Storage,
                    Shifts.Storage);
                Base.ValueType = bTexture ? EShaderParameterValueType::Texture : EShaderParameterValueType::Storage;
                Base.Access = ParsedType.Access != EShaderParameterAccess::None
                    ? ParsedType.Access
                    : EShaderParameterAccess::ReadWrite;
                Base.BindingSlot = StorageSlot++;
                OutReflection.Parameters.Add(Base);
                continue;
            }

            if (LogicalKind == "samplerState")
            {
                AssignEngineBinding(
                    EShaderParameterKind::Sampler,
                    ShaderRegisterSpaces::Sampler,
                    Shifts.Sampler);
                Base.ValueType = EShaderParameterValueType::Sampler;
                Base.Access = EShaderParameterAccess::ReadOnly;
                Base.BindingSlot = SamplerOrdinal++;
                OutReflection.Parameters.Add(Base);
                continue;
            }

            // Storage bindings are also exposed through descriptor tables in some
            // reflection dialects; classify a leftover resource by its shape.
            if (ParsedType.ValueType == EShaderParameterValueType::Storage)
            {
                const bool bWritable = ParsedType.Access == EShaderParameterAccess::WriteOnly
                    || ParsedType.Access == EShaderParameterAccess::ReadWrite;
                AssignEngineBinding(
                    EShaderParameterKind::StorageBuffer,
                    bWritable ? ShaderRegisterSpaces::Storage : ShaderRegisterSpaces::Texture,
                    bWritable ? Shifts.Storage : Shifts.Texture);
                Base.ValueType = EShaderParameterValueType::Storage;
                Base.Access = ParsedType.Access != EShaderParameterAccess::None
                    ? ParsedType.Access
                    : (bWritable ? EShaderParameterAccess::ReadWrite : EShaderParameterAccess::ReadOnly);
                Base.BindingSlot = StorageSlot++;
                OutReflection.Parameters.Add(Base);
            }
        }

        // Storage resources use a distinct slot range after the shared
        // sampled-texture/sampler namespace.
        const uint32_t SharedResourceSlots = std::max(SampledTextureOrdinal, SamplerOrdinal);
        uint32_t NextStorageSlot = SharedResourceSlots;
        for (FShaderStageParameter& Parameter : OutReflection.Parameters)
        {
            if (Parameter.Kind == EShaderParameterKind::StorageBuffer
                || Parameter.Kind == EShaderParameterKind::StorageTexture)
            {
                Parameter.BindingSlot = NextStorageSlot++;
            }
        }
        return true;
    }

    bool ReadShaderReflection(
        const FString& ReflectionPath,
        EShaderStage Stage,
        const FString& EntryPoint,
        const FShaderBindingShifts& Shifts,
        FShaderStageReflection& OutReflection)
    {
        TArray<uint8_t> ReflectionBytes;
        if (!FFileSystem::ReadFile(
                ReflectionPath, ReflectionBytes, 64ull * 1024ull * 1024ull))
            return false;
        return ReadShaderReflectionBytes(
            ReflectionBytes, Stage, EntryPoint, Shifts, OutReflection);
    }

    const char* GetHostToolDirectory()
    {
#if defined(_WIN32)
        return "Windows-AMD64";
#elif defined(__APPLE__)
#if defined(__aarch64__)
        return "MacOS-ARM64";
#elif defined(__x86_64__)
        return "MacOS-x86_64";
#else
        return nullptr;
#endif
#elif defined(__linux__) && defined(__x86_64__)
        return "Linux-x86_64";
#else
        return nullptr;
#endif
    }

    FString ResolveSlangCompiler(const FString& OverridePath)
    {
        if (!OverridePath.IsEmpty())
            return FPaths::GetAbsolutePath(OverridePath);

        const char* PlatformDirectory = GetHostToolDirectory();
        if (!PlatformDirectory)
            return FString();

#if defined(_WIN32)
        constexpr const char* ToolName = "slangc.exe";
#else
        constexpr const char* ToolName = "slangc";
#endif

        TArray<FString> Roots;
        const FString ExecutablePath = FPlatformProcess::GetExecutablePath();
        if (!ExecutablePath.IsEmpty())
            Roots.Add(FPaths::GetDirectoryName(ExecutablePath));
        const FString WorkingDirectory = FPlatformProcess::GetWorkingDirectory();
        if (!WorkingDirectory.IsEmpty())
            Roots.Add(WorkingDirectory);

        for (const FString& Root : Roots)
        {
            FString CandidateRoot = Root;
            for (int32_t Depth = 0; Depth < 8 && !CandidateRoot.IsEmpty(); ++Depth)
            {
                const FString BuildTools = FPaths::Combine(
                    FPaths::Combine(CandidateRoot, FString("BuildTools")), FString(PlatformDirectory));
                const FString Candidate = FPaths::Combine(BuildTools, FString(ToolName));
                if (FFileSystem::IsRegularFile(Candidate))
                    return FPaths::GetAbsolutePath(Candidate);

                const FString Parent = FPaths::GetDirectoryName(CandidateRoot);
                if (Parent.IsEmpty() || Parent == CandidateRoot)
                    break;
                CandidateRoot = Parent;
            }
        }
        return FString();
    }

    const char* GetStageName(EShaderStage Stage)
    {
        switch (Stage)
        {
        case EShaderStage::Vertex: return "vertex";
        case EShaderStage::Fragment: return "fragment";
        case EShaderStage::Compute: return "compute";
        default: return nullptr;
        }
    }

    bool RunSlang(
        const FString& Executable,
        const TArray<FString>& Arguments,
        const FString& WorkingDirectory)
    {
        if (!FPlatformProcess::AddExecutableDirectoryToLibrarySearchPath(Executable))
        {
            TELOS_LOG(LogCore, Warning,
                "[Shaders] Could not prepare the library search path for compiler '{}'.",
                Executable.CStr());
        }
        const FString InputPath = Arguments.IsEmpty() ? FString() : Arguments[0];
        const char* TargetName = "unknown";
        for (int32_t Index = 0; Index + 1 < Arguments.Num(); ++Index)
        {
            if (Arguments[Index] == "-target")
            {
                TargetName = Arguments[Index + 1].CStr();
                break;
            }
        }

        TELOS_LOG(LogCore, Info,
            "[Shaders] Launching slangc target '{}' for '{}'.",
            TargetName, InputPath.CStr());

        const auto StartTime = std::chrono::steady_clock::now();
        int32_t ReturnCode = -1;
        FString ProcessError;
        if (!FPlatformProcess::ExecProcess(
            Executable, Arguments, WorkingDirectory, ReturnCode, &ProcessError))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Could not run Slang compiler '{}' for target '{}' and input '{}': {}",
                Executable.CStr(), TargetName, InputPath.CStr(),
                ProcessError.IsEmpty() ? "no platform diagnostic was returned" : ProcessError.CStr());
            return false;
        }

        const int64_t ElapsedMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - StartTime).count();
        if (ReturnCode != 0)
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Slang target '{}' for '{}' failed with exit code {} after {} ms.",
                TargetName, InputPath.CStr(), ReturnCode, ElapsedMilliseconds);
            return false;
        }

        TELOS_LOG(LogCore, Info,
            "[Shaders] Slang target '{}' for '{}' finished in {} ms.",
            TargetName, InputPath.CStr(), ElapsedMilliseconds);
        return true;
    }

    bool ReadSlangDependencies(const FString& Path, TArray<FString>& OutDependencies)
    {
        TArray<uint8_t> Bytes;
        if (Path.IsEmpty() || !FFileSystem::ReadFile(
                Path, Bytes, static_cast<uint64_t>(TArray<uint8_t>::MaxSize)))
            return false;
        if (Bytes.IsEmpty())
            return false;

        const std::string Text(reinterpret_cast<const char*>(Bytes.GetData()),
            static_cast<std::size_t>(Bytes.Num()));
        bool bEscaped = false;
        bool bAfterTarget = false;
        std::string Token;
        for (std::size_t CharacterIndex = 0; CharacterIndex < Text.size(); ++CharacterIndex)
        {
            const char Character = Text[CharacterIndex];
            if (bEscaped)
            {
                if (Character != '\n')
                    Token.push_back(Character);
                bEscaped = false;
                continue;
            }
            if (Character == '\\')
            {
                bEscaped = true;
                continue;
            }
            if (!bAfterTarget && Character == ':')
            {
                // Make-style depfiles use ':' as the target separator, but
                // Windows absolute paths also contain a drive-letter colon.
                if (Token.size() == 1
                    && std::isalpha(static_cast<unsigned char>(Token.front()))
                    && CharacterIndex + 1 < Text.size()
                    && (Text[CharacterIndex + 1] == '/' || Text[CharacterIndex + 1] == '\\'))
                {
                    Token.push_back(Character);
                    continue;
                }
                bAfterTarget = true;
                Token.clear();
                continue;
            }
            if (!bAfterTarget)
                continue;
            if (Character == ' ' || Character == '\t' || Character == '\r' || Character == '\n')
            {
                if (!Token.empty())
                {
                    OutDependencies.Add(FString(Token.c_str()));
                    Token.clear();
                }
                continue;
            }
            Token.push_back(Character);
        }
        if (bEscaped)
            Token.push_back('\\');
        if (!Token.empty())
            OutDependencies.Add(FString(Token.c_str()));
        return bAfterTarget && !OutDependencies.IsEmpty();
    }
}

bool FShaderCompileDesc::IsValid() const
{
    return GetStageName(Stage) != nullptr
        && !SourcePath.IsEmpty()
        && !EntryPoint.IsEmpty()
        && !OutputPath.IsEmpty()
        && !Target.IsEmpty()
        && [&]()
        {
            const std::string Path(SourcePath.CStr(), static_cast<std::size_t>(SourcePath.Len()));
            const std::size_t Dot = Path.find_last_of('.');
            return Dot != std::string::npos && Path.substr(Dot) == ".slang";
        }();
}

bool FShaderCompiler::ConfigureCompileTarget(
    EShaderCompilerBackend Backend,
    FShaderCompileDesc& InOutDesc)
{
    InOutDesc.bColumnMajorMatrices = false;
    InOutDesc.BindingShifts = {};

    switch (Backend)
    {
    case EShaderCompilerBackend::Vulkan:
    case EShaderCompilerBackend::OpenGL:
        InOutDesc.Target = "spirv";
        InOutDesc.Profile = "glsl_450";
        InOutDesc.BindingShifts = MakeEngineBindingShifts();
        return true;
    case EShaderCompilerBackend::Direct3D11:
        InOutDesc.Target = "dxbc";
        InOutDesc.Profile = "sm_5_0";
        return true;
    case EShaderCompilerBackend::Direct3D12:
        InOutDesc.Target = "dxil";
        InOutDesc.Profile = "sm_6_0";
        return true;
    case EShaderCompilerBackend::Metal:
        // Slang selects the platform Metal language version itself.
        InOutDesc.Target = "metal";
        InOutDesc.Profile = "";
        return true;
    case EShaderCompilerBackend::OpenGLES:
        TELOS_LOG(LogCore, Error,
            "[Shaders] OpenGLES cooking is not supported: an ESSL translation path is required.");
        return false;
    default:
        TELOS_LOG(LogCore, Error, "[Shaders] Unknown shader compiler backend.");
        return false;
    }
}

bool FShaderCompiler::DiscoverEntryPoints(
    const FShaderCompileDesc& SourceDesc,
    TArray<FShaderEntryPointDesc>& OutEntryPoints,
    TArray<FString>* OutDependencies)
{
    OutEntryPoints.Empty();
    if (OutDependencies)
        OutDependencies->Empty();

    const FString SourcePath = FPaths::GetAbsolutePath(SourceDesc.SourcePath);
    if (SourcePath.IsEmpty() || !FFileSystem::IsRegularFile(SourcePath))
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Cannot discover entry points because source '{}' does not exist.",
            SourceDesc.SourcePath.CStr());
        return false;
    }

    const FString CompilerPath = ResolveSlangCompiler(SourceDesc.SlangCompilerPath);
    if (CompilerPath.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Could not locate slangc while discovering '{}'.",
            SourcePath.CStr());
        return false;
    }

    FString TemporaryRoot;
    if (!FFileSystem::GetTemporaryDirectory(TemporaryRoot))
        return false;

    static std::atomic<uint64_t> NextDiscoveryId{ 0 };
    const uint64_t DiscoveryId = NextDiscoveryId.fetch_add(1, std::memory_order_relaxed);
    const uint64_t TimeToken = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::string DirectoryName =
        "ShaderDiscovery_" + std::to_string(TimeToken) + "_" + std::to_string(DiscoveryId);
    const FString OutputDirectory = FPaths::Combine(
        FPaths::Combine(TemporaryRoot, FString("TelosEngine")),
        FString(DirectoryName.c_str()));
    if (!FFileSystem::CreateDirectoryTree(OutputDirectory))
        return false;

    const FString BinaryPath = FPaths::Combine(OutputDirectory, FString("Discovery.spv"));
    const FString ReflectionPath = FPaths::Combine(OutputDirectory, FString("Discovery.reflection.json"));
    const FString DependencyPath = FPaths::Combine(OutputDirectory, FString("Discovery.d"));

    TArray<FString> Arguments;
    Arguments.Add(SourcePath);
    Arguments.Add("-target");
    Arguments.Add("spirv");
    Arguments.Add("-profile");
    Arguments.Add("glsl_450");
    Arguments.Add("-matrix-layout-row-major");
    // Allow helper modules that contain no entry points or unresolved imports;
    // the reflection array may legitimately be empty for such a source file.
    Arguments.Add("-incomplete-library");
    Arguments.Add("-minimum-slang-optimization");
    // Do not specify -entry or -stage: Slang discovers all source-declared
    // [shader("vertex|fragment|compute")] functions in this module.
    Arguments.Add("-fvk-use-entrypoint-name");
    const FShaderBindingShifts BindingShifts = MakeEngineBindingShifts();
    const auto AddBindingShift = [&Arguments](const char* Option, uint32_t Shift)
    {
        Arguments.Add(Option);
        Arguments.Add(FString(std::to_string(Shift).c_str()));
        Arguments.Add("all");
    };
    AddBindingShift("-fvk-b-shift", BindingShifts.UniformBuffer);
    AddBindingShift("-fvk-t-shift", BindingShifts.Texture);
    AddBindingShift("-fvk-s-shift", BindingShifts.Sampler);
    AddBindingShift("-fvk-u-shift", BindingShifts.Storage);
    Arguments.Add("-o");
    Arguments.Add(BinaryPath);
    Arguments.Add("-depfile");
    Arguments.Add(DependencyPath);
    Arguments.Add("-reflection-json");
    Arguments.Add(ReflectionPath);
    for (const FString& IncludeDirectory : SourceDesc.IncludeDirectories)
    {
        Arguments.Add("-I");
        Arguments.Add(IncludeDirectory);
    }
    for (const FString& Definition : SourceDesc.Definitions)
    {
        Arguments.Add("-D");
        Arguments.Add(Definition);
    }

    const bool bCompiled = RunSlang(
        CompilerPath, Arguments, SourceDesc.WorkingDirectory);
    if (!bCompiled)
    {
        FFileSystem::RemoveDirectoryTree(OutputDirectory);
        TELOS_LOG(LogCore, Error,
            "[Shaders] E_SHADER_DISCOVERY_FAILED: Slang could not discover entry points in '{}'.",
            SourcePath.CStr());
        return false;
    }

    TArray<uint8_t> ReflectionBytes;
    if (!FFileSystem::ReadFile(
            ReflectionPath, ReflectionBytes, 64ull * 1024ull * 1024ull))
    {
        FFileSystem::RemoveDirectoryTree(OutputDirectory);
        TELOS_LOG(LogCore, Error,
            "[Shaders] Slang produced no entry-point reflection for '{}'.",
            SourcePath.CStr());
        return false;
    }

    const std::string ReflectionText(
        reinterpret_cast<const char*>(ReflectionBytes.GetData()),
        static_cast<std::size_t>(ReflectionBytes.Num()));
    FJsonValue Root;
    FJsonParser Parser(ReflectionText);
    if (!Parser.Parse(Root))
    {
        FFileSystem::RemoveDirectoryTree(OutputDirectory);
        TELOS_LOG(LogCore, Error,
            "[Shaders] Slang produced malformed entry-point reflection for '{}'.",
            SourcePath.CStr());
        return false;
    }

    const FJsonValue* EntryPoints = Root.Find("entryPoints");
    if (!EntryPoints || EntryPoints->Kind != FJsonValue::EKind::Array)
    {
        FFileSystem::RemoveDirectoryTree(OutputDirectory);
        TELOS_LOG(LogCore, Error,
            "[Shaders] Reflection for '{}' does not contain an entryPoints array.",
            SourcePath.CStr());
        return false;
    }

    for (const FJsonValue& Entry : EntryPoints->Elements)
    {
        const std::string* Name = GetString(Entry.Find("name"));
        const std::string* StageName = GetString(Entry.Find("stage"));
        if (!Name || Name->empty() || !StageName)
        {
            FFileSystem::RemoveDirectoryTree(OutputDirectory);
            TELOS_LOG(LogCore, Error,
                "[Shaders] Reflection for '{}' contains an incomplete entry-point record.",
                SourcePath.CStr());
            OutEntryPoints.Empty();
            return false;
        }

        FShaderEntryPointDesc EntryPoint;
        EntryPoint.Name = FString(Name->c_str());
        if (*StageName == "vertex")
            EntryPoint.Stage = EShaderStage::Vertex;
        else if (*StageName == "fragment" || *StageName == "pixel")
            EntryPoint.Stage = EShaderStage::Fragment;
        else if (*StageName == "compute")
            EntryPoint.Stage = EShaderStage::Compute;
        else
        {
            FFileSystem::RemoveDirectoryTree(OutputDirectory);
            TELOS_LOG(LogCore, Error,
                "[Shaders] Entry point '{}' in '{}' uses unsupported stage '{}'.",
                Name->c_str(), SourcePath.CStr(), StageName->c_str());
            OutEntryPoints.Empty();
            return false;
        }

        bool bDuplicate = false;
        for (const FShaderEntryPointDesc& Existing : OutEntryPoints)
        {
            if (Existing.Name == EntryPoint.Name && Existing.Stage == EntryPoint.Stage)
            {
                bDuplicate = true;
                break;
            }
        }
        if (!bDuplicate)
            OutEntryPoints.Add(EntryPoint);
    }

    if (OutDependencies)
    {
        if (!ReadSlangDependencies(DependencyPath, *OutDependencies))
        {
            OutDependencies->Empty();
            FFileSystem::RemoveDirectoryTree(OutputDirectory);
            TELOS_LOG(LogCore, Error,
                "[Shaders] Slang did not produce valid dependencies while discovering '{}'.",
                SourcePath.CStr());
            return false;
        }
    }

    FFileSystem::RemoveDirectoryTree(OutputDirectory);
    return true;
}

bool FShaderCompiler::CompileToTarget(
    const FShaderCompileDesc& Desc,
    FShaderStageInterface* OutInterface,
    FShaderStageReflection* OutReflection)
{
    if (!Desc.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Invalid Slang compilation description.");
        return false;
    }

    const FString SourcePath = FPaths::GetAbsolutePath(Desc.SourcePath);
    if (SourcePath.IsEmpty() || !FFileSystem::IsRegularFile(SourcePath))
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Slang source does not exist: '{}'.", Desc.SourcePath.CStr());
        return false;
    }

    const FString OutputPath = FPaths::GetAbsolutePath(Desc.OutputPath);
    if (OutputPath.IsEmpty())
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Could not resolve target output path.");
        return false;
    }

    const FString OutputDirectory = FPaths::GetDirectoryName(OutputPath);
    if (!OutputDirectory.IsEmpty() && !FFileSystem::CreateDirectoryTree(OutputDirectory))
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Could not create shader target directory.");
        return false;
    }

    const FString ReflectionFilePath = Desc.ReflectionPath.IsEmpty()
        ? FString((std::string(OutputPath.CStr(), static_cast<std::size_t>(OutputPath.Len())) + ".reflection.json").c_str())
        : FPaths::GetAbsolutePath(Desc.ReflectionPath);
    const FString DependencyFilePath = Desc.DependencyFilePath.IsEmpty()
        ? FString((std::string(OutputPath.CStr(), static_cast<std::size_t>(OutputPath.Len())) + ".d").c_str())
        : FPaths::GetAbsolutePath(Desc.DependencyFilePath);
    const bool bLowerHlslRegisterSpaces = Desc.Target == "dxil";
    const FString HlslIntermediatePath = bLowerHlslRegisterSpaces
        ? FString((std::string(OutputPath.CStr(), static_cast<std::size_t>(OutputPath.Len())) + ".hlsl").c_str())
        : FString();
    FFileSystem::RemoveFile(OutputPath);
    FFileSystem::RemoveFile(ReflectionFilePath);
    FFileSystem::RemoveFile(DependencyFilePath);
    if (!HlslIntermediatePath.IsEmpty())
        FFileSystem::RemoveFile(HlslIntermediatePath);
    const FString CompilerPath = ResolveSlangCompiler(Desc.SlangCompilerPath);
    if (CompilerPath.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Could not locate slangc. Expected BuildTools/<platform>/slangc.");
        return false;
    }

    const auto CleanupFailedCompile = [&]()
    {
        FFileSystem::RemoveFile(OutputPath);
        FFileSystem::RemoveFile(ReflectionFilePath);
        FFileSystem::RemoveFile(DependencyFilePath);
        if (!HlslIntermediatePath.IsEmpty() && !Desc.bKeepIntermediate)
            FFileSystem::RemoveFile(HlslIntermediatePath);
    };
    const auto AddStageArguments = [&](TArray<FString>& Arguments,
        const FString& InputPath, const FString& Target)
    {
        Arguments.Add(InputPath);
        Arguments.Add("-target");
        Arguments.Add(Target);
        if (!Desc.Profile.IsEmpty())
        {
            Arguments.Add("-profile");
            Arguments.Add(Desc.Profile);
        }
        Arguments.Add(Desc.bColumnMajorMatrices
            ? "-matrix-layout-column-major" : "-matrix-layout-row-major");
        Arguments.Add("-entry");
        Arguments.Add(Desc.EntryPoint);
        Arguments.Add("-stage");
        Arguments.Add(GetStageName(Desc.Stage));
    };

    // Direct3D 12 requires the compiled DXIL bindings to carry the same
    // register spaces as the engine pipeline layouts. Slang's DXIL target
    // assigns space 0 to implicit HLSL register classes, so generate HLSL
    // first, lower its register annotations to explicit engine spaces, and
    // assemble that HLSL into the final DXIL container.
    if (bLowerHlslRegisterSpaces)
    {
        TArray<FString> HlslArguments;
        HlslArguments.Add(SourcePath);
        HlslArguments.Add("-target");
        HlslArguments.Add("hlsl");
        if (!Desc.Profile.IsEmpty())
        {
            HlslArguments.Add("-profile");
            HlslArguments.Add(Desc.Profile);
        }
        HlslArguments.Add(Desc.bColumnMajorMatrices
            ? "-matrix-layout-column-major" : "-matrix-layout-row-major");
        HlslArguments.Add("-entry");
        HlslArguments.Add(Desc.EntryPoint);
        HlslArguments.Add("-stage");
        HlslArguments.Add(GetStageName(Desc.Stage));
        HlslArguments.Add("-o");
        HlslArguments.Add(HlslIntermediatePath);
        HlslArguments.Add("-depfile");
        HlslArguments.Add(DependencyFilePath);
        if (OutInterface || OutReflection)
        {
            HlslArguments.Add("-reflection-json");
            HlslArguments.Add(ReflectionFilePath);
        }
        for (const FString& IncludeDirectory : Desc.IncludeDirectories)
        {
            HlslArguments.Add("-I");
            HlslArguments.Add(IncludeDirectory);
        }
        for (const FString& Definition : Desc.Definitions)
        {
            HlslArguments.Add("-D");
            HlslArguments.Add(Definition);
        }
        if (!RunSlang(CompilerPath, HlslArguments, Desc.WorkingDirectory))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_COMPILER_FAILED: {} entry '{}' from '{}' failed during DXIL HLSL generation/reflection.",
                GetStageName(Desc.Stage), Desc.EntryPoint.CStr(), Desc.SourcePath.CStr());
            CleanupFailedCompile();
            return false;
        }

        uint64_t HlslSize = 0;
        if (!FFileSystem::IsRegularFile(HlslIntermediatePath)
            || !FFileSystem::GetFileSize(HlslIntermediatePath, HlslSize) || HlslSize == 0)
        {
            TELOS_LOG(LogCore, Error, "[Shaders] Slang produced no intermediate HLSL output.");
            CleanupFailedCompile();
            return false;
        }
        if (!RewriteGeneratedHlslRegisterSpaces(HlslIntermediatePath))
        {
            CleanupFailedCompile();
            return false;
        }

        TArray<FString> BytecodeArguments;
        AddStageArguments(BytecodeArguments, HlslIntermediatePath, Desc.Target);
        BytecodeArguments.Add("-o");
        BytecodeArguments.Add(OutputPath);
        if (!RunSlang(CompilerPath, BytecodeArguments, Desc.WorkingDirectory))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_TARGET_COMPILATION_FAILED: {} entry '{}' from '{}' could not be compiled for target '{}'.",
                GetStageName(Desc.Stage), Desc.EntryPoint.CStr(),
                Desc.SourcePath.CStr(), Desc.Target.CStr());
            CleanupFailedCompile();
            return false;
        }
        if (!Desc.bKeepIntermediate)
            FFileSystem::RemoveFile(HlslIntermediatePath);
    }
    else
    {
        TArray<FString> Arguments;
        AddStageArguments(Arguments, SourcePath, Desc.Target);
        if (Desc.Target == "spirv")
        {
            // Slang names SPIR-V entry points "main" by default. Keep the engine
            // entry point name so RHI backends can address the compiled stage.
            Arguments.Add("-fvk-use-entrypoint-name");

            // RHI descriptor layouts use one binding namespace. HLSL's b/t/s/u
            // register classes are independent, so ask Slang to apply the engine's
            // class shifts even to resources without explicit register annotations.
            const auto AddBindingShift = [&Arguments](const char* Option, uint32_t Shift)
            {
                Arguments.Add(Option);
                Arguments.Add(FString(std::to_string(Shift).c_str()));
                Arguments.Add("all");
            };
            AddBindingShift("-fvk-b-shift", Desc.BindingShifts.UniformBuffer);
            AddBindingShift("-fvk-t-shift", Desc.BindingShifts.Texture);
            AddBindingShift("-fvk-s-shift", Desc.BindingShifts.Sampler);
            AddBindingShift("-fvk-u-shift", Desc.BindingShifts.Storage);
        }
        Arguments.Add("-o");
        Arguments.Add(OutputPath);
        Arguments.Add("-depfile");
        Arguments.Add(DependencyFilePath);
        if (OutInterface || OutReflection)
        {
            Arguments.Add("-reflection-json");
            Arguments.Add(ReflectionFilePath);
        }

        for (const FString& IncludeDirectory : Desc.IncludeDirectories)
        {
            Arguments.Add("-I");
            Arguments.Add(IncludeDirectory);
        }
        for (const FString& Definition : Desc.Definitions)
        {
            Arguments.Add("-D");
            Arguments.Add(Definition);
        }

        if (!RunSlang(CompilerPath, Arguments, Desc.WorkingDirectory))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_TARGET_COMPILATION_FAILED: {} entry '{}' from '{}' could not be compiled for target '{}'.",
                GetStageName(Desc.Stage), Desc.EntryPoint.CStr(),
                Desc.SourcePath.CStr(), Desc.Target.CStr());
            CleanupFailedCompile();
            return false;
        }
    }

    uint64_t OutputSize = 0;
    if (!FFileSystem::IsRegularFile(OutputPath)
        || !FFileSystem::GetFileSize(OutputPath, OutputSize) || OutputSize == 0)
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Slang produced no target output.");
        CleanupFailedCompile();
        return false;
    }
    TArray<FString> Dependencies;
    if (!ReadSlangDependencies(DependencyFilePath, Dependencies))
    {
        CleanupFailedCompile();
        TELOS_LOG(LogCore, Error, "[Shaders] Slang did not produce a valid dependency file.");
        return false;
    }

    // Descriptor-based targets compile Slang's register classes in one binding
    // namespace using disjoint class shifts. Lower those compilation-only shifts
    // into the engine binding model's (register space, binding) pairs before the
    // module is consumed by RHI backends.
    if (Desc.Target == "spirv")
    {
        if (!HasAnyBindingShift(Desc.BindingShifts)
            || !RewriteSpirvDescriptorBindingSpaces(OutputPath, Desc.BindingShifts))
        {
            CleanupFailedCompile();
            if (!HasAnyBindingShift(Desc.BindingShifts))
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] SPIR-V compilation requires engine binding shifts for descriptor space lowering.");
            }
            return false;
        }
    }

    if (OutInterface || OutReflection)
    {
        FShaderStageReflection Reflection;
        if (!ReadShaderReflection(
                ReflectionFilePath, Desc.Stage, Desc.EntryPoint,
                Desc.BindingShifts, Reflection))
        {
            FFileSystem::RemoveFile(OutputPath);
            FFileSystem::RemoveFile(ReflectionFilePath);
            FFileSystem::RemoveFile(DependencyFilePath);
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_REFLECTION_FAILED: Could not read reflection for {} entry '{}' from '{}'.",
                GetStageName(Desc.Stage), Desc.EntryPoint.CStr(), ReflectionFilePath.CStr());
            return false;
        }
        if (OutInterface)
            *OutInterface = Reflection.Interface;
        if (OutReflection)
        {
            Reflection.Dependencies = eastl::move(Dependencies);
            *OutReflection = Reflection;
        }
        if (!Desc.bKeepReflectionJson)
            FFileSystem::RemoveFile(ReflectionFilePath);
    }
    if (!Desc.bKeepDependencyFile)
        FFileSystem::RemoveFile(DependencyFilePath);
    return true;
}

bool FShaderCompiler::LoadCompiledStage(
    const FString& OutputPath,
    const FString& ReflectionPath,
    const FString& DependencyFilePath,
    EShaderStage Stage,
    const FString& EntryPoint,
    const FShaderBindingShifts& BindingShifts,
    FShaderStageInterface* OutInterface,
    FShaderStageReflection* OutReflection)
{
    if (OutputPath.IsEmpty() || ReflectionPath.IsEmpty() || EntryPoint.IsEmpty()
        || (Stage != EShaderStage::Vertex
            && Stage != EShaderStage::Fragment
            && Stage != EShaderStage::Compute))
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Invalid cooked shader-stage description.");
        return false;
    }

    uint64_t BinarySize = 0;
    if (!FFileSystem::IsRegularFile(OutputPath)
        || !FFileSystem::GetFileSize(OutputPath, BinarySize)
        || BinarySize == 0)
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Cooked shader binary is missing or empty: '{}'.",
            OutputPath.CStr());
        return false;
    }

    FShaderStageReflection Reflection;
    if (!ReadShaderReflection(
            ReflectionPath, Stage, EntryPoint, BindingShifts, Reflection))
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Could not reconstruct reflection for cooked {} entry '{}' from '{}'.",
            GetStageName(Stage), EntryPoint.CStr(), ReflectionPath.CStr());
        return false;
    }

    if (!DependencyFilePath.IsEmpty()
        && FFileSystem::IsRegularFile(DependencyFilePath))
    {
        if (!ReadSlangDependencies(
                DependencyFilePath, Reflection.Dependencies))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Cooked dependency metadata is malformed: '{}'.",
                DependencyFilePath.CStr());
            return false;
        }
    }

    if (OutInterface)
        *OutInterface = Reflection.Interface;
    if (OutReflection)
        *OutReflection = eastl::move(Reflection);
    return true;
}

bool FShaderCompiler::LoadCompiledStage(
    const TArray<uint8_t>& BinaryBytes,
    const TArray<uint8_t>& ReflectionBytes,
    const FString& DependencyFilePath,
    EShaderStage Stage,
    const FString& EntryPoint,
    const FShaderBindingShifts& BindingShifts,
    FShaderStageInterface* OutInterface,
    FShaderStageReflection* OutReflection)
{
    if (BinaryBytes.IsEmpty() || ReflectionBytes.IsEmpty() || EntryPoint.IsEmpty()
        || (Stage != EShaderStage::Vertex
            && Stage != EShaderStage::Fragment
            && Stage != EShaderStage::Compute))
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Invalid in-memory cooked shader-stage description.");
        return false;
    }

    FShaderStageReflection Reflection;
    if (!ReadShaderReflectionBytes(
            ReflectionBytes, Stage, EntryPoint, BindingShifts, Reflection))
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Could not reconstruct reflection for cooked {} entry '{}'.",
            GetStageName(Stage), EntryPoint.CStr());
        return false;
    }

    if (!DependencyFilePath.IsEmpty()
        && FFileSystem::IsRegularFile(DependencyFilePath))
    {
        if (!ReadSlangDependencies(
                DependencyFilePath, Reflection.Dependencies))
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Cooked dependency metadata is malformed: '{}'.",
                DependencyFilePath.CStr());
            return false;
        }
    }

    if (OutInterface)
        *OutInterface = Reflection.Interface;
    if (OutReflection)
        *OutReflection = eastl::move(Reflection);
    return true;
}

bool FShaderCompiler::CompileProgramToTarget(
    const FShaderCompileDesc& VertexDesc,
    const FShaderCompileDesc& FragmentDesc,
    FShaderStageInterface* OutVertexInterface,
    FShaderStageInterface* OutFragmentInterface,
    FShaderStageReflection* OutVertexReflection,
    FShaderStageReflection* OutFragmentReflection)
{
    if (VertexDesc.Stage != EShaderStage::Vertex
        || FragmentDesc.Stage != EShaderStage::Fragment
        || VertexDesc.Target != FragmentDesc.Target
        || VertexDesc.Profile != FragmentDesc.Profile
        || VertexDesc.bColumnMajorMatrices != FragmentDesc.bColumnMajorMatrices
        || VertexDesc.SlangCompilerPath != FragmentDesc.SlangCompilerPath
        || VertexDesc.OutputPath == FragmentDesc.OutputPath)
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Vertex and fragment stages must use distinct outputs and the same Slang target.");
        return false;
    }

    if (!CompileToTarget(VertexDesc, OutVertexInterface, OutVertexReflection))
    {
        return false;
    }
    if (!CompileToTarget(FragmentDesc, OutFragmentInterface, OutFragmentReflection))
    {
        FFileSystem::RemoveFile(VertexDesc.OutputPath);
        return false;
    }
    return true;
}

bool FShaderCompiler::CompileComputeToTarget(
    const FShaderCompileDesc& Desc,
    FShaderStageReflection* OutReflection)
{
    if (Desc.Stage != EShaderStage::Compute)
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Compute shader compilation requires a compute-stage description.");
        return false;
    }
    return CompileToTarget(Desc, nullptr, OutReflection);
}
