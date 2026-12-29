#include "Shaders.h"

#include "RenderCore/ShaderProgramFactory.h"
#include "Rendering/ShaderProgramBuilder.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

#include "Logging/Log.h"

namespace
{
    bool MaterializeShaderSource(
        const FString& SourcePath,
        const FString& SourceText,
        const FString& GeneratedPath,
        FString& OutPath)
    {
        if (!SourcePath.IsEmpty())
        {
            OutPath = SourcePath;
            return true;
        }

        if (SourceText.IsEmpty())
            return false;

        const std::string Text(SourceText.CStr(), static_cast<std::size_t>(SourceText.Len()));
        TArray<uint8_t> Bytes;
        Bytes.SetNum(static_cast<int32_t>(Text.size()));
        if (!Text.empty())
            std::copy(Text.begin(), Text.end(), reinterpret_cast<char*>(Bytes.GetData()));
        if (!FFileSystem::WriteFileAtomically(GeneratedPath, Bytes))
            return false;

        OutPath = GeneratedPath;
        return true;
    }


    struct FCookedShaderRecord
    {
        std::string Source;
        std::string EntryPoint;
        std::string Stage;
        std::string Backend;
        std::string Target;
        std::string Binary;
        std::string Reflection;
    };

    bool ReadJsonStringField(
        const std::string& Object,
        const char* FieldName,
        std::string& OutValue)
    {
        const std::string Key = std::string("\"") + FieldName + "\"";
        const std::size_t KeyPosition = Object.find(Key);
        if (KeyPosition == std::string::npos)
            return false;

        std::size_t Position = Object.find(':', KeyPosition + Key.size());
        if (Position == std::string::npos)
            return false;
        ++Position;
        while (Position < Object.size()
            && (Object[Position] == ' ' || Object[Position] == '\t'
                || Object[Position] == '\r' || Object[Position] == '\n'))
            ++Position;
        if (Position >= Object.size() || Object[Position++] != '"')
            return false;

        OutValue.clear();
        while (Position < Object.size())
        {
            char Character = Object[Position++];
            if (Character == '"')
                return true;
            if (Character != '\\')
            {
                if (static_cast<unsigned char>(Character) < 0x20u)
                    return false;
                OutValue.push_back(Character);
                continue;
            }

            if (Position >= Object.size())
                return false;
            Character = Object[Position++];
            switch (Character)
            {
            case '"': OutValue.push_back('"'); break;
            case '\\': OutValue.push_back('\\'); break;
            case '/': OutValue.push_back('/'); break;
            case 'b': OutValue.push_back('\b'); break;
            case 'f': OutValue.push_back('\f'); break;
            case 'n': OutValue.push_back('\n'); break;
            case 'r': OutValue.push_back('\r'); break;
            case 't': OutValue.push_back('\t'); break;
            default:
                // The cooker emits non-ASCII UTF-8 directly. Control characters
                // are invalid in shader identities and output paths.
                return false;
            }
        }
        return false;
    }

    bool ParseShaderCatalog(
        const FString& CatalogPath,
        std::vector<FCookedShaderRecord>& OutRecords)
    {
        TArray<uint8_t> Bytes;
        if (!FFileSystem::ReadFile(CatalogPath, Bytes, 64ull * 1024ull * 1024ull)
            || Bytes.IsEmpty())
            return false;

        const std::string Json(
            reinterpret_cast<const char*>(Bytes.GetData()),
            static_cast<std::size_t>(Bytes.Num()));
        const std::size_t VersionKey = Json.find("\"schemaVersion\"");
        if (VersionKey == std::string::npos)
            return false;
        const std::size_t VersionColon = Json.find(':', VersionKey);
        if (VersionColon == std::string::npos)
            return false;
        std::size_t VersionPosition = VersionColon + 1;
        while (VersionPosition < Json.size()
            && (Json[VersionPosition] == ' ' || Json[VersionPosition] == '\t'))
            ++VersionPosition;
        if (VersionPosition >= Json.size() || Json[VersionPosition] != '1')
            return false;
        if (VersionPosition + 1 < Json.size()
            && Json[VersionPosition + 1] >= '0' && Json[VersionPosition + 1] <= '9')
            return false;

        const std::size_t ShaderArrayKey = Json.find("\"shaders\"");
        if (ShaderArrayKey == std::string::npos)
            return false;
        const std::size_t ArrayStart = Json.find('[', ShaderArrayKey);
        if (ArrayStart == std::string::npos)
            return false;

        OutRecords.clear();
        bool bInsideString = false;
        bool bEscaped = false;
        int32_t ObjectDepth = 0;
        std::size_t ObjectStart = std::string::npos;
        for (std::size_t Index = ArrayStart + 1; Index < Json.size(); ++Index)
        {
            const char Character = Json[Index];
            if (bInsideString)
            {
                if (bEscaped)
                    bEscaped = false;
                else if (Character == '\\')
                    bEscaped = true;
                else if (Character == '"')
                    bInsideString = false;
                continue;
            }
            if (Character == '"')
            {
                bInsideString = true;
                continue;
            }
            if (Character == '{')
            {
                if (ObjectDepth++ == 0)
                    ObjectStart = Index;
                continue;
            }
            if (Character == '}')
            {
                if (ObjectDepth <= 0)
                    return false;
                if (--ObjectDepth == 0 && ObjectStart != std::string::npos)
                {
                    const std::string Object =
                        Json.substr(ObjectStart, Index - ObjectStart + 1);
                    FCookedShaderRecord Record;
                    if (!ReadJsonStringField(Object, "source", Record.Source)
                        || !ReadJsonStringField(Object, "entryPoint", Record.EntryPoint)
                        || !ReadJsonStringField(Object, "stage", Record.Stage)
                        || !ReadJsonStringField(Object, "backend", Record.Backend)
                        || !ReadJsonStringField(Object, "target", Record.Target)
                        || !ReadJsonStringField(Object, "binary", Record.Binary)
                        || !ReadJsonStringField(Object, "reflection", Record.Reflection))
                    {
                        return false;
                    }
                    OutRecords.emplace_back(std::move(Record));
                    ObjectStart = std::string::npos;
                }
                continue;
            }
            if (Character == ']' && ObjectDepth == 0)
                return true;
        }
        return false;
    }

    std::string NormalizeShaderIdentity(const FString& Input)
    {
        std::string Value(Input.CStr(), static_cast<std::size_t>(Input.Len()));
        std::replace(Value.begin(), Value.end(), '\\', '/');

        constexpr std::string_view ContentShaderRoot = "Content/Shaders/";
        const std::size_t RootPosition = Value.find(ContentShaderRoot);
        if (RootPosition != std::string::npos)
            Value.erase(0, RootPosition + ContentShaderRoot.size());

        while (Value.compare(0, 2, "./") == 0)
            Value.erase(0, 2);
        return Value;
    }

    bool IsSafeCatalogRelativePath(const std::string& Path)
    {
        if (Path.empty() || Path.front() == '/' || Path.find(':') != std::string::npos)
            return false;

        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Path.size(); ++Index)
        {
            if (Index != Path.size() && Path[Index] != '/' && Path[Index] != '\\')
                continue;
            const std::string_view Segment(Path.data() + SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return false;
            SegmentStart = Index + 1;
        }
        return true;
    }

    const char* GetCookedBackendName(ERenderGraphicsAPI API)
    {
        switch (API)
        {
        case ERenderGraphicsAPI::Vulkan: return "Vulkan";
        case ERenderGraphicsAPI::Direct3D11: return "Direct3D11";
        case ERenderGraphicsAPI::Direct3D12: return "Direct3D12";
        case ERenderGraphicsAPI::Metal: return "Metal";
        case ERenderGraphicsAPI::OpenGL: return "OpenGL";
        case ERenderGraphicsAPI::OpenGLES: return "OpenGLES";
        default: return nullptr;
        }
    }

    const char* GetCookedTargetName(ERenderGraphicsAPI API)
    {
        switch (API)
        {
        case ERenderGraphicsAPI::Vulkan:
        case ERenderGraphicsAPI::OpenGL: return "spirv";
        case ERenderGraphicsAPI::Direct3D11: return "dxbc";
        case ERenderGraphicsAPI::Direct3D12: return "dxil";
        case ERenderGraphicsAPI::Metal: return "metal";
        default: return nullptr;
        }
    }

    bool FindCookedRecord(
        const std::vector<FCookedShaderRecord>& Records,
        const std::string& Source,
        const FString& EntryPoint,
        const char* Stage,
        const char* Backend,
        const char* Target,
        FCookedShaderRecord& OutRecord)
    {
        for (const FCookedShaderRecord& Record : Records)
        {
            if (Record.Source == Source
                && Record.EntryPoint == EntryPoint.CStr()
                && Record.Stage == Stage
                && Record.Backend == Backend
                && Record.Target == Target)
            {
                OutRecord = Record;
                return true;
            }
        }
        return false;
    }

    bool BuildCookedCompileDescription(
        const FString& CookedDirectory,
        const FCookedShaderRecord& Record,
        const FString& SourcePath,
        EShaderStage Stage,
        const FString& EntryPoint,
        FShaderCompileDesc& OutDesc)
    {
        if (!IsSafeCatalogRelativePath(Record.Binary)
            || !IsSafeCatalogRelativePath(Record.Reflection))
            return false;

        OutDesc = FShaderCompileDesc();
        OutDesc.SourcePath = SourcePath;
        OutDesc.EntryPoint = EntryPoint;
        OutDesc.Stage = Stage;
        OutDesc.OutputPath = FPaths::Combine(
            CookedDirectory, FString(Record.Binary.c_str()));
        OutDesc.ReflectionPath = FPaths::Combine(
            CookedDirectory, FString(Record.Reflection.c_str()));
        OutDesc.DependencyFilePath = FString(
            (std::string(OutDesc.OutputPath.CStr()) + ".d").c_str());
        return FFileSystem::IsRegularFile(OutDesc.OutputPath)
            && FFileSystem::IsRegularFile(OutDesc.ReflectionPath);
    }

    bool TryBuildCookedProgramDescription(
        FRenderDevice& Device,
        const FShaderProgramSourceDesc& Source,
        FShaderProgramCompileDesc& OutDesc)
    {
        const char* Backend = GetCookedBackendName(Device.GetGraphicsAPI());
        const char* Target = GetCookedTargetName(Device.GetGraphicsAPI());
        if (!Backend || !Target)
            return false;

        const FString Identity = !Source.ShaderSourceIdentity.IsEmpty()
            ? Source.ShaderSourceIdentity
            : (Source.IsCompute() ? Source.ComputeSourcePath : Source.VertexSourcePath);
        const std::string NormalizedIdentity = NormalizeShaderIdentity(Identity);
        if (NormalizedIdentity.empty())
            return false;

        // The shader source can belong to a package other than the running executable.
        // Engine-owned shaders use EngineDirectory as WorkingDirectory; project-owned
        // shaders use their project root. Prefer that package's catalog, then the
        // executable package's catalog for ordinary project shader sources.
        std::vector<FString> CandidateCookedDirectories;
        const auto AddCandidateDirectory = [&CandidateCookedDirectories](const FString& Root)
        {
            if (Root.IsEmpty())
                return;

            const FString Candidate = FPaths::Combine(
                FPaths::Combine(Root, FString("Assets")), FString("Shaders"));
            for (const FString& Existing : CandidateCookedDirectories)
                if (Existing == Candidate)
                    return;
            CandidateCookedDirectories.push_back(Candidate);
        };

        AddCandidateDirectory(Source.WorkingDirectory);
        const FString ExecutablePath = FPlatformProcess::GetExecutablePath();
        AddCandidateDirectory(FPaths::GetDirectoryName(ExecutablePath));

        for (const FString& CookedDirectory : CandidateCookedDirectories)
        {
            const FString CatalogPath = FPaths::Combine(
                CookedDirectory, FString("ShaderCatalog.json"));
            std::vector<FCookedShaderRecord> Records;
            if (!ParseShaderCatalog(CatalogPath, Records))
                continue;

            FShaderProgramCompileDesc CandidateDesc;
            CandidateDesc.DebugName = Source.DebugName;

            if (Source.IsCompute())
            {
                FCookedShaderRecord Record;
                if (!FindCookedRecord(
                        Records, NormalizedIdentity, Source.ComputeEntryPoint,
                        "compute", Backend, Target, Record))
                {
                    continue;
                }

                if (BuildCookedCompileDescription(
                        CookedDirectory, Record, Source.ComputeSourcePath,
                        EShaderStage::Compute, Source.ComputeEntryPoint,
                        CandidateDesc.ComputeShader))
                {
                    OutDesc = CandidateDesc;
                    return true;
                }
                continue;
            }

            FCookedShaderRecord VertexRecord;
            FCookedShaderRecord FragmentRecord;
            if (!FindCookedRecord(
                    Records, NormalizedIdentity, Source.VertexEntryPoint,
                    "vertex", Backend, Target, VertexRecord)
                || !FindCookedRecord(
                    Records, NormalizedIdentity, Source.FragmentEntryPoint,
                    "fragment", Backend, Target, FragmentRecord))
            {
                continue;
            }

            if (BuildCookedCompileDescription(
                    CookedDirectory, VertexRecord, Source.VertexSourcePath,
                    EShaderStage::Vertex, Source.VertexEntryPoint,
                    CandidateDesc.VertexShader)
                && BuildCookedCompileDescription(
                    CookedDirectory, FragmentRecord, Source.FragmentSourcePath,
                    EShaderStage::Fragment, Source.FragmentEntryPoint,
                    CandidateDesc.FragmentShader))
            {
                OutDesc = CandidateDesc;
                return true;
            }
        }

        return false;
    }

    class FSlangShaderProgramFactory final : public IShaderProgramFactory
    {
    public:
        bool CreateProgram(
            FRenderDevice& Device,
            const FShaderProgramSourceDesc& Desc,
            FShaderProgram& OutProgram) override
        {
            FShaderProgramCompileDesc CookedDesc;
            if (TryBuildCookedProgramDescription(Device, Desc, CookedDesc))
            {
                if (FShaderProgramBuilder::CreateFromCooked(Device, CookedDesc, OutProgram))
                    return true;

                TELOS_LOG(LogCore, Warning,
                    "[Shaders] Cooked artifacts for '{}' could not create a program; falling back to source compilation.",
                    Desc.DebugName.CStr());
            }

            const bool bCompute = Desc.IsCompute();
            if (bCompute)
            {
                if ((Desc.ComputeSourcePath.IsEmpty() && Desc.ComputeSource.IsEmpty())
                    || Desc.ComputeEntryPoint.IsEmpty())
                {
                    TELOS_LOG(LogCore, Error,
                        "[Shaders] E_SHADER_PROGRAM_SOURCE_INVALID: '{}': compute programs require source and a compute entry point.",
                        Desc.DebugName.CStr());
                    return false;
                }
            }
            else if ((Desc.VertexSourcePath.IsEmpty() && Desc.VertexSource.IsEmpty())
                || (Desc.FragmentSourcePath.IsEmpty() && Desc.FragmentSource.IsEmpty())
                || Desc.VertexEntryPoint.IsEmpty()
                || Desc.FragmentEntryPoint.IsEmpty())
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_PROGRAM_SOURCE_INVALID: '{}': graphics programs require vertex and pixel source plus both entry-point names.",
                    Desc.DebugName.CStr());
                return false;
            }

            static std::atomic<uint64_t> NextBuildId{0};

            FString TemporaryRoot;
            if (!FFileSystem::GetTemporaryDirectory(TemporaryRoot))
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_TEMPORARY_DIRECTORY_FAILED: '{}' could not resolve a temporary shader build directory.",
                    Desc.DebugName.CStr());
                return false;
            }

            const FString OutputDirectory = FPaths::Combine(
                FPaths::Combine(
                    FPaths::Combine(TemporaryRoot, FString("TelosEngine")),
                    FString("Shaders")),
                FString(("Program_" + std::to_string(NextBuildId.fetch_add(1))).c_str()));

            if (!FFileSystem::CreateDirectoryTree(OutputDirectory))
                return false;

            FShaderProgramCompileDesc CompileDesc;
            CompileDesc.DebugName = Desc.DebugName;

            if (bCompute)
            {
                auto ApplyCompileSettings = [&](FShaderCompileDesc& CompileShader)
                {
                    CompileShader.WorkingDirectory = Desc.WorkingDirectory;
                    CompileShader.IncludeDirectories = Desc.IncludeDirectories;
                    CompileShader.Definitions = Desc.Definitions;
                    CompileShader.bKeepIntermediate = Desc.bKeepIntermediate;
                };

                if (!MaterializeShaderSource(
                        Desc.ComputeSourcePath,
                        Desc.ComputeSource,
                        FPaths::Combine(OutputDirectory, FString("Compute.slang")),
                        CompileDesc.ComputeShader.SourcePath))
                {
                    FFileSystem::RemoveDirectoryTree(OutputDirectory);
                    return false;
                }

                CompileDesc.ComputeShader.EntryPoint = Desc.ComputeEntryPoint;
                CompileDesc.ComputeShader.Stage = EShaderStage::Compute;
                CompileDesc.ComputeShader.OutputPath =
                    FPaths::Combine(OutputDirectory, FString("Compute.shaderbin"));
                ApplyCompileSettings(CompileDesc.ComputeShader);
            }
            else
            {
                if (!MaterializeShaderSource(
                        Desc.VertexSourcePath,
                        Desc.VertexSource,
                        FPaths::Combine(OutputDirectory, FString("Vertex.slang")),
                        CompileDesc.VertexShader.SourcePath)
                    || !MaterializeShaderSource(
                        Desc.FragmentSourcePath,
                        Desc.FragmentSource,
                        FPaths::Combine(OutputDirectory, FString("Fragment.slang")),
                        CompileDesc.FragmentShader.SourcePath))
                {
                    FFileSystem::RemoveDirectoryTree(OutputDirectory);
                    return false;
                }

                CompileDesc.VertexShader.EntryPoint = Desc.VertexEntryPoint;
                CompileDesc.VertexShader.Stage = EShaderStage::Vertex;
                CompileDesc.VertexShader.OutputPath =
                    FPaths::Combine(OutputDirectory, FString("Vertex.shaderbin"));
                CompileDesc.VertexShader.WorkingDirectory = Desc.WorkingDirectory;
                CompileDesc.VertexShader.IncludeDirectories = Desc.IncludeDirectories;
                CompileDesc.VertexShader.Definitions = Desc.Definitions;
                CompileDesc.VertexShader.bKeepIntermediate = Desc.bKeepIntermediate;

                CompileDesc.FragmentShader.EntryPoint = Desc.FragmentEntryPoint;
                CompileDesc.FragmentShader.Stage = EShaderStage::Fragment;
                CompileDesc.FragmentShader.OutputPath =
                    FPaths::Combine(OutputDirectory, FString("Fragment.shaderbin"));
                CompileDesc.FragmentShader.WorkingDirectory = Desc.WorkingDirectory;
                CompileDesc.FragmentShader.IncludeDirectories = Desc.IncludeDirectories;
                CompileDesc.FragmentShader.Definitions = Desc.Definitions;
                CompileDesc.FragmentShader.bKeepIntermediate = Desc.bKeepIntermediate;
            }

            const bool bCreated =
                FShaderProgramBuilder::CompileAndCreate(Device, CompileDesc, OutProgram);

            if (!Desc.bKeepIntermediate)
            {
                FFileSystem::RemoveDirectoryTree(OutputDirectory);
            }

            return bCreated;
        }
    };

    FSlangShaderProgramFactory GShaderProgramFactory;
}

IShaderProgramFactory& GetShaderProgramFactory()
{
    return GShaderProgramFactory;
}
