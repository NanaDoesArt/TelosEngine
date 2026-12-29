#include "Rendering/ShaderProjectCooker.h"

#include "Core.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Unknown shader cooking error.");
        return false;
    }

    void ClearError(FString* OutError)
    {
        if (OutError)
            OutError->Empty();
    }

    const char* GetStageName(EShaderStage Stage)
    {
        switch (Stage)
        {
        case EShaderStage::Vertex: return "vertex";
        case EShaderStage::Fragment: return "fragment";
        case EShaderStage::Compute: return "compute";
        default: return "unknown";
        }
    }

    const char* GetStageDirectoryName(EShaderStage Stage)
    {
        switch (Stage)
        {
        case EShaderStage::Vertex: return "Vertex";
        case EShaderStage::Fragment: return "Fragment";
        case EShaderStage::Compute: return "Compute";
        default: return "Unknown";
        }
    }

    const char* GetBackendName(EShaderCompilerBackend Backend)
    {
        switch (Backend)
        {
        case EShaderCompilerBackend::Vulkan: return "Vulkan";
        case EShaderCompilerBackend::Direct3D11: return "Direct3D11";
        case EShaderCompilerBackend::Direct3D12: return "Direct3D12";
        case EShaderCompilerBackend::Metal: return "Metal";
        case EShaderCompilerBackend::OpenGL: return "OpenGL";
        case EShaderCompilerBackend::OpenGLES: return "OpenGLES";
        default: return "Unknown";
        }
    }

    const char* GetBinaryExtension(const FString& Target)
    {
        if (Target == "spirv") return "spv";
        if (Target == "dxbc") return "dxbc";
        if (Target == "dxil") return "dxil";
        if (Target == "metal") return "msl";
        return nullptr;
    }

    std::string NormalizeRelativePath(const FString& Path)
    {
        std::string Result(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        std::replace(Result.begin(), Result.end(), '\\', '/');
        return Result;
    }

    bool IsSafeIdentityPrefix(const std::string& Prefix)
    {
        if (Prefix.empty() || Prefix.front() == '/' || Prefix.find(':') != std::string::npos)
            return false;

        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Prefix.size(); ++Index)
        {
            if (Index != Prefix.size() && Prefix[Index] != '/')
                continue;
            const std::string_view Segment(
                Prefix.data() + SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return false;
            SegmentStart = Index + 1;
        }
        return true;
    }

    std::string RemoveSlangExtension(std::string Path)
    {
        constexpr std::string_view Extension = ".slang";
        if (Path.size() >= Extension.size()
            && Path.compare(Path.size() - Extension.size(), Extension.size(), Extension) == 0)
        {
            Path.resize(Path.size() - Extension.size());
        }
        return Path;
    }

    std::string EscapeJson(const std::string& Value)
    {
        static constexpr char Hex[] = "0123456789abcdef";
        std::string Result;
        Result.reserve(Value.size() + 8);
        for (unsigned char Character : Value)
        {
            switch (Character)
            {
            case '"': Result += "\\\""; break;
            case '\\': Result += "\\\\"; break;
            case '\b': Result += "\\b"; break;
            case '\f': Result += "\\f"; break;
            case '\n': Result += "\\n"; break;
            case '\r': Result += "\\r"; break;
            case '\t': Result += "\\t"; break;
            default:
                if (Character < 0x20)
                {
                    Result += "\\u00";
                    Result += Hex[(Character >> 4) & 0xF];
                    Result += Hex[Character & 0xF];
                }
                else
                {
                    Result += static_cast<char>(Character);
                }
                break;
            }
        }
        return Result;
    }

    bool WriteTextFile(const FString& Path, const std::string& Text)
    {
        if (Path.IsEmpty()
            || Text.size() > static_cast<std::size_t>(TArray<uint8_t>::MaxSize))
            return false;

        TArray<uint8_t> Bytes;
        Bytes.SetNum(static_cast<int32_t>(Text.size()));
        if (!Text.empty())
            std::memcpy(Bytes.GetData(), Text.data(), Text.size());
        return FFileSystem::WriteFileAtomically(Path, Bytes);
    }

    void AddUniquePath(TArray<FString>& Paths, const FString& Candidate)
    {
        if (Candidate.IsEmpty())
            return;
        for (const FString& Existing : Paths)
            if (Existing == Candidate)
                return;
        Paths.Add(Candidate);
    }

    std::string EscapeMakePath(const FString& Path)
    {
        std::string Value(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        std::string Escaped;
        Escaped.reserve(Value.size() + 8);
        for (char Character : Value)
        {
            // Emit portable separators so Windows paths use the drive-letter
            // form recognized by CMake/Ninja depfile parsers.
            if (Character == '\\')
                Character = '/';
            if (Character == ' ' || Character == '#')
                Escaped.push_back('\\');
            if (Character == '$')
                Escaped.push_back('$');
            Escaped.push_back(Character);
        }
        return Escaped;
    }

    bool WriteDependencyFile(
        const FString& Path,
        const FString& Target,
        const TArray<FString>& Dependencies)
    {
        std::ostringstream Output;
        Output << EscapeMakePath(Target) << ":";
        for (const FString& Dependency : Dependencies)
            Output << " " << EscapeMakePath(Dependency);
        Output << "\n";
        return WriteTextFile(Path, Output.str());
    }
}

bool FShaderProjectCooker::CookProject(
    const FShaderProjectCookDesc& Desc,
    FString* OutError)
{
    ClearError(OutError);
    const auto CookStartTime = std::chrono::steady_clock::now();
    if (Desc.SourceDirectory.IsEmpty() || Desc.OutputDirectory.IsEmpty()
        || Desc.StampFilePath.IsEmpty() || Desc.DependencyFilePath.IsEmpty())
        return SetError(OutError, "Shader cooking requires source, output, stamp, and dependency paths.");

    if (!FFileSystem::IsDirectory(Desc.SourceDirectory))
        return SetError(OutError, "The project's shader source directory does not exist.");

    const std::string SourceIdentityPrefix =
        NormalizeRelativePath(Desc.SourceIdentityPrefix);
    if (!SourceIdentityPrefix.empty()
        && !IsSafeIdentityPrefix(SourceIdentityPrefix))
    {
        return SetError(OutError, "The shader source identity prefix is not a safe relative path.");
    }

    if (Desc.Backends.IsEmpty())
        return SetError(OutError, "The project does not declare any shader cooking backends.");

    TArray<FString> RelativeSources;
    if (!FFileSystem::EnumerateFilesRecursively(
            Desc.SourceDirectory, FString(".slang"), RelativeSources, OutError))
        return SetError(OutError, "Could not completely enumerate the project's Slang shader sources.");

    TELOS_LOG(LogCore, Info,
        "[Shaders] Found {} Slang source files for {} target backends.",
        RelativeSources.Num(), Desc.Backends.Num());

    TArray<FString> IncludeDirectories = Desc.IncludeDirectories;
    AddUniquePath(IncludeDirectories, Desc.SourceDirectory);

    struct FCookedRecord
    {
        FString Source;
        FString EntryPoint;
        FString Stage;
        FString Backend;
        FString Target;
        FString Binary;
        FString Reflection;
    };
    std::vector<FCookedRecord> CookedRecords;
    TArray<FString> Dependencies;

    const FString CookedShaderDirectory =
        FPaths::Combine(Desc.OutputDirectory, FString("Assets/Shaders"));
    if (!FFileSystem::CreateDirectoryTree(CookedShaderDirectory, OutError))
        return SetError(OutError, "Could not create the project's cooked shader directory.");

    TELOS_LOG(LogCore, Info,
        "[Shaders] Discovering Slang entry points under '{}'.",
        Desc.SourceDirectory.CStr());

    for (const FString& RelativeSource : RelativeSources)
    {
        const FString SourcePath = FPaths::Combine(Desc.SourceDirectory, RelativeSource);

        FShaderCompileDesc DiscoveryDesc;
        DiscoveryDesc.SourcePath = SourcePath;
        DiscoveryDesc.WorkingDirectory = Desc.ProjectDirectory;
        DiscoveryDesc.IncludeDirectories = IncludeDirectories;
        DiscoveryDesc.Definitions = Desc.Definitions;

        TELOS_LOG(LogCore, Info,
            "[Shaders] Discovering entry points in '{}'.", SourcePath.CStr());
        const auto DiscoveryStartTime = std::chrono::steady_clock::now();

        TArray<FShaderEntryPointDesc> EntryPoints;
        TArray<FString> SourceDependencies;
        if (!FShaderCompiler::DiscoverEntryPoints(
                DiscoveryDesc, EntryPoints, &SourceDependencies))
        {
            return SetError(OutError, "Could not discover entry points in a project shader source.");
        }
        const int64_t DiscoveryMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - DiscoveryStartTime).count();
        TELOS_LOG(LogCore, Info,
            "[Shaders] Discovered {} entry points in '{}' in {} ms.",
            EntryPoints.Num(), SourcePath.CStr(), DiscoveryMilliseconds);

        for (const FString& Dependency : SourceDependencies)
            AddUniquePath(Dependencies, Dependency);

        if (EntryPoints.IsEmpty())
            continue;

        std::string RelativeText = NormalizeRelativePath(RelativeSource);
        if (!SourceIdentityPrefix.empty())
            RelativeText = SourceIdentityPrefix + "/" + RelativeText;
        const std::string SourceAssetPath = RemoveSlangExtension(RelativeText);
        for (const FShaderEntryPointDesc& EntryPoint : EntryPoints)
        {
            for (EShaderCompilerBackend Backend : Desc.Backends)
            {
                FShaderCompileDesc CompileDesc;
                CompileDesc.SourcePath = SourcePath;
                CompileDesc.EntryPoint = EntryPoint.Name;
                CompileDesc.Stage = EntryPoint.Stage;
                CompileDesc.WorkingDirectory = Desc.ProjectDirectory;
                CompileDesc.IncludeDirectories = IncludeDirectories;
                CompileDesc.Definitions = Desc.Definitions;
                CompileDesc.bKeepReflectionJson = true;
                CompileDesc.bKeepDependencyFile = true;
                if (!FShaderCompiler::ConfigureCompileTarget(Backend, CompileDesc))
                    return SetError(OutError, "Could not configure one of the project's shader backends.");

                const char* Extension = GetBinaryExtension(CompileDesc.Target);
                if (!Extension)
                    return SetError(OutError, "The selected shader backend has no binary file extension.");

                const std::string EntryDirectory =
                    SourceAssetPath + "/" + GetStageDirectoryName(EntryPoint.Stage)
                    + "/" + std::string(EntryPoint.Name.CStr());
                const FString EntryOutputDirectory = FPaths::Combine(
                    CookedShaderDirectory, FString(EntryDirectory.c_str()));
                if (!FFileSystem::CreateDirectoryTree(EntryOutputDirectory, OutError))
                    return SetError(OutError, "Could not create a shader entry-point output directory.");

                const std::string BackendFile =
                    std::string(GetBackendName(Backend)) + "." + Extension;
                CompileDesc.OutputPath = FPaths::Combine(
                    EntryOutputDirectory, FString(BackendFile.c_str()));
                CompileDesc.DependencyFilePath =
                    FString((std::string(CompileDesc.OutputPath.CStr()) + ".d").c_str());

                TELOS_LOG(LogCore, Info,
                    "[Shaders] Cooking {} entry '{}' for backend '{}' (target '{}').",
                    GetStageName(EntryPoint.Stage), EntryPoint.Name.CStr(),
                    GetBackendName(Backend), CompileDesc.Target.CStr());
                const auto CompileStartTime = std::chrono::steady_clock::now();

                FShaderStageReflection Reflection;
                if (!FShaderCompiler::CompileToTarget(
                        CompileDesc, nullptr, &Reflection))
                    return SetError(OutError, "Failed to compile one of the discovered shader entry points.");

                const int64_t CompileMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - CompileStartTime).count();
                TELOS_LOG(LogCore, Info,
                    "[Shaders] Cooked {} entry '{}' for backend '{}' in {} ms.",
                    GetStageName(EntryPoint.Stage), EntryPoint.Name.CStr(),
                    GetBackendName(Backend), CompileMilliseconds);

                for (const FString& Dependency : Reflection.Dependencies)
                    AddUniquePath(Dependencies, Dependency);

                FCookedRecord Record;
                Record.Source = FString(RelativeText.c_str());
                Record.EntryPoint = EntryPoint.Name;
                Record.Stage = FString(GetStageName(EntryPoint.Stage));
                Record.Backend = FString(GetBackendName(Backend));
                Record.Target = CompileDesc.Target;
                const std::string BinaryRelativePath = EntryDirectory + "/" + BackendFile;
                Record.Binary = FString(BinaryRelativePath.c_str());
                Record.Reflection = FString(
                    (BinaryRelativePath + ".reflection.json").c_str());
                CookedRecords.emplace_back(std::move(Record));
            }
        }
    }

    std::ostringstream Catalog;
    Catalog << "{\n  \"schemaVersion\": 1,\n  \"shaders\": [";
    for (std::size_t Index = 0; Index < CookedRecords.size(); ++Index)
    {
        const FCookedRecord& Record = CookedRecords[Index];
        Catalog << (Index == 0 ? "\n" : ",\n")
            << "    { \"source\": \"" << EscapeJson(std::string(Record.Source.CStr()))
            << "\", \"entryPoint\": \"" << EscapeJson(std::string(Record.EntryPoint.CStr()))
            << "\", \"stage\": \"" << EscapeJson(std::string(Record.Stage.CStr()))
            << "\", \"backend\": \"" << EscapeJson(std::string(Record.Backend.CStr()))
            << "\", \"target\": \"" << EscapeJson(std::string(Record.Target.CStr()))
            << "\", \"binary\": \"" << EscapeJson(std::string(Record.Binary.CStr()))
            << "\", \"reflection\": \"" << EscapeJson(std::string(Record.Reflection.CStr()))
            << "\" }";
    }
    if (!CookedRecords.empty())
        Catalog << "\n  ";
    Catalog << "]\n}\n";

    const FString CatalogPath =
        FPaths::Combine(CookedShaderDirectory, FString("ShaderCatalog.json"));
    if (!WriteTextFile(CatalogPath, Catalog.str()))
        return SetError(OutError, "Could not publish the generated shader catalog.");

    if (!WriteDependencyFile(Desc.DependencyFilePath, Desc.StampFilePath, Dependencies))
        return SetError(OutError, "Could not publish the shader cook dependency file.");

    if (!WriteTextFile(Desc.StampFilePath, Catalog.str()))
        return SetError(OutError, "Could not publish the shader cook completion stamp.");

    const int64_t TotalCookMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - CookStartTime).count();
    TELOS_LOG(LogCore, Info,
        "[Shaders] Cooked {} shader entry-point/backend combinations into '{}' in {} ms.",
        static_cast<uint32_t>(CookedRecords.size()), CookedShaderDirectory.CStr(),
        TotalCookMilliseconds);
    return true;
}
