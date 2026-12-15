#include "Rendering/ShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <filesystem>
#include <fstream>
#include <system_error>
#include <string>
#include <utility>
#include <vector>

namespace
{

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

    EShaderScalarType GetScalarType(const FJsonValue* Type)
    {
        if (!Type) return EShaderScalarType::Unknown;
        const FJsonValue* Kind = Type->Find("kind");
        const std::string* KindText = GetString(Kind);
        if (KindText && *KindText == "vector")
            return GetScalarType(Type->Find("elementType"));
        const std::string* Scalar = GetString(Type->Find("scalarType"));
        if (!Scalar) return EShaderScalarType::Unknown;
        if (*Scalar == "float64") return EShaderScalarType::Double;
        if (Scalar->find("float") == 0 || Scalar->find("bfloat") == 0) return EShaderScalarType::Float;
        if (*Scalar == "bool") return EShaderScalarType::Bool;
        if (Scalar->find("uint") == 0) return EShaderScalarType::UInt;
        if (Scalar->find("int") == 0) return EShaderScalarType::Int;
        return EShaderScalarType::Unknown;
    }

    uint8_t GetComponentCount(const FJsonValue* Type)
    {
        if (!Type) return 0;
        const std::string* Kind = GetString(Type->Find("kind"));
        if (!Kind) return 0;
        if (*Kind == "vector") return static_cast<uint8_t>(GetUnsigned(Type->Find("elementCount")));
        if (*Kind == "scalar") return 1;
        return 0;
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
            FShaderInterfaceVariable Variable;
            if (Name) Variable.Name = FString(Name->c_str());
            if (Semantic) Variable.Semantic = FString(Semantic->c_str());
            Variable.SemanticIndex = GetUnsigned(Parameter.Find("semanticIndex"));
            Variable.Location = Binding ? GetUnsigned(Binding->Find("index")) : 0;
            Variable.ScalarType = GetScalarType(Type);
            Variable.ComponentCount = GetComponentCount(Type);
            Variable.bSystemValue = Semantic && Semantic->compare(0, 3, "SV_") == 0;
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

    bool ReadShaderInterface(
        const std::filesystem::path& ReflectionPath,
        EShaderStage Stage,
        const FString& EntryPoint,
        FShaderStageInterface& OutInterface)
    {
        std::ifstream Input(ReflectionPath, std::ios::binary);
        if (!Input) return false;
        std::ostringstream Contents;
        Contents << Input.rdbuf();
        if (Input.bad()) return false;

        const std::string ReflectionText = Contents.str();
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
                ReflectParameter(Parameter, OutInterface, false);

        const FJsonValue* Result = Selected->Find("result");
        if (Result) ReflectParameter(*Result, OutInterface, true);
        return true;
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

    std::filesystem::path ResolveSlangCompiler(const FString& OverridePath)
    {
        namespace fs = std::filesystem;
        if (!OverridePath.IsEmpty())
        {
            std::error_code Error;
            const fs::path AbsolutePath = fs::absolute(fs::path(OverridePath.CStr()), Error);
            return Error ? fs::path{} : AbsolutePath;
        }

        const char* PlatformDirectory = GetHostToolDirectory();
        if (!PlatformDirectory)
        {
            return {};
        }

#if defined(_WIN32)
        constexpr const char* ToolName = "slangc.exe";
#else
        constexpr const char* ToolName = "slangc";
#endif

        std::vector<fs::path> Roots;
        const FString ExecutablePath = FPlatformProcess::GetExecutablePath();
        if (!ExecutablePath.IsEmpty())
        {
            Roots.emplace_back(fs::path(ExecutablePath.CStr()).parent_path());
        }
        const FString WorkingDirectory = FPlatformProcess::GetWorkingDirectory();
        if (!WorkingDirectory.IsEmpty())
        {
            Roots.emplace_back(WorkingDirectory.CStr());
        }

        for (const fs::path& Root : Roots)
        {
            fs::path CandidateRoot = Root;
            for (int32_t Depth = 0; Depth < 8 && !CandidateRoot.empty(); ++Depth)
            {
                const fs::path Candidate = CandidateRoot / "BuildTools" / PlatformDirectory / ToolName;
                std::error_code Error;
                if (fs::is_regular_file(Candidate, Error) && !Error)
                {
                    return fs::absolute(Candidate, Error);
                }
                CandidateRoot = CandidateRoot.parent_path();
            }
        }
        return {};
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
        const std::filesystem::path& Executable,
        const TArray<FString>& Arguments,
        const FString& WorkingDirectory)
    {
        int32_t ReturnCode = -1;
        if (!FPlatformProcess::ExecProcess(
            FString(Executable.string().c_str()), Arguments, WorkingDirectory, ReturnCode))
        {
            TELOS_LOG(LogCore, Error, "[Shaders] Failed to start Slang compiler '{}'.",
                Executable.string().c_str());
            return false;
        }
        if (ReturnCode != 0)
        {
            TELOS_LOG(LogCore, Error, "[Shaders] Slang compiler failed with exit code {}.", ReturnCode);
            return false;
        }
        return true;
    }
}

bool FShaderCompileDesc::IsValid() const
{
    return GetStageName(Stage) != nullptr
        && !SourcePath.IsEmpty()
        && !EntryPoint.IsEmpty()
        && !OutputPath.IsEmpty()
        && !IntermediateTarget.IsEmpty()
        && !IntermediateProfile.IsEmpty()
        && std::filesystem::path(SourcePath.CStr()).extension() == ".slang";
}

bool FShaderCompiler::CompileToIntermediate(
    const FShaderCompileDesc& Desc,
    FShaderStageInterface* OutInterface)
{
    namespace fs = std::filesystem;
    if (!Desc.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Invalid Slang compilation description.");
        return false;
    }

    std::error_code Error;
    const fs::path SourcePath = fs::absolute(Desc.SourcePath.CStr(), Error);
    if (Error || !fs::is_regular_file(SourcePath, Error) || Error)
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Slang source does not exist: '{}'.", Desc.SourcePath.CStr());
        return false;
    }

    const fs::path OutputPath = fs::absolute(Desc.OutputPath.CStr(), Error);
    if (Error)
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Could not resolve intermediate output path.");
        return false;
    }

    if (!OutputPath.parent_path().empty())
    {
        fs::create_directories(OutputPath.parent_path(), Error);
        if (Error)
        {
            TELOS_LOG(LogCore, Error, "[Shaders] Could not create shader output directory.");
            return false;
        }
    }

    fs::remove(OutputPath, Error);
    const fs::path ReflectionPath(OutputPath.string() + ".reflection.json");
    fs::remove(ReflectionPath, Error);
    const fs::path CompilerPath = ResolveSlangCompiler(Desc.SlangCompilerPath);
    if (CompilerPath.empty())
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Could not locate slangc. Expected BuildTools/<platform>/slangc.");
        return false;
    }

    TArray<FString> Arguments;
    Arguments.Add(FString(SourcePath.string().c_str()));
    Arguments.Add("-target");
    Arguments.Add(Desc.IntermediateTarget);
    Arguments.Add("-profile");
    Arguments.Add(Desc.IntermediateProfile);
    Arguments.Add(Desc.bColumnMajorMatrices
        ? "-matrix-layout-column-major" : "-matrix-layout-row-major");
    Arguments.Add("-entry");
    Arguments.Add(Desc.EntryPoint);
    Arguments.Add("-stage");
    Arguments.Add(GetStageName(Desc.Stage));
    Arguments.Add("-o");
    Arguments.Add(FString(OutputPath.string().c_str()));
    if (OutInterface)
    {
        Arguments.Add("-reflection-json");
        Arguments.Add(FString(ReflectionPath.string().c_str()));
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
        if (!Desc.bKeepIntermediate)
        {
            fs::remove(OutputPath, Error);
        }
        fs::remove(ReflectionPath, Error);
        return false;
    }

    Error.clear();
    if (!fs::is_regular_file(OutputPath, Error) || Error
        || fs::file_size(OutputPath, Error) == 0 || Error)
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Slang produced no intermediate source.");
        fs::remove(OutputPath, Error);
        fs::remove(ReflectionPath, Error);
        return false;
    }
    if (OutInterface)
    {
        OutInterface->Inputs.Empty();
        OutInterface->Outputs.Empty();
        if (!ReadShaderInterface(ReflectionPath, Desc.Stage, Desc.EntryPoint, *OutInterface))
        {
            fs::remove(OutputPath, Error);
            fs::remove(ReflectionPath, Error);
            TELOS_LOG(LogCore, Error, "[Shaders] Could not read Slang stage-interface reflection.");
            return false;
        }
        fs::remove(ReflectionPath, Error);
    }
    return true;
}

bool FShaderCompiler::CompileProgramToIntermediate(
    const FShaderCompileDesc& VertexDesc,
    const FShaderCompileDesc& FragmentDesc,
    FShaderStageInterface* OutVertexInterface,
    FShaderStageInterface* OutFragmentInterface)
{
    if (VertexDesc.Stage != EShaderStage::Vertex
        || FragmentDesc.Stage != EShaderStage::Fragment
        || VertexDesc.IntermediateTarget != FragmentDesc.IntermediateTarget
        || VertexDesc.IntermediateProfile != FragmentDesc.IntermediateProfile
        || VertexDesc.bColumnMajorMatrices != FragmentDesc.bColumnMajorMatrices
        || VertexDesc.SlangCompilerPath != FragmentDesc.SlangCompilerPath
        || VertexDesc.OutputPath == FragmentDesc.OutputPath)
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Vertex and fragment stages must use distinct outputs and the same Slang target.");
        return false;
    }

    if (!CompileToIntermediate(VertexDesc, OutVertexInterface))
    {
        return false;
    }
    if (!CompileToIntermediate(FragmentDesc, OutFragmentInterface))
    {
        std::error_code Error;
        std::filesystem::remove(VertexDesc.OutputPath.CStr(), Error);
        return false;
    }
    return true;
}
