#include "Rendering/ShaderProjectCooker.h"

#include "Core.h"
#include "Misc/ContentArchive.h"
#include "Misc/ContentPackage.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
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

    bool IsSafeRelativePath(const FString& Path)
    {
        if (Path.IsEmpty())
            return false;
        const std::string_view Text(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        if (Text.front() == '/' || Text.back() == '/')
            return false;
        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Text.size(); ++Index)
        {
            if (Index != Text.size() && Text[Index] != '/')
                continue;
            const std::string_view Segment = Text.substr(SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return false;
            for (const unsigned char Character : Segment)
            {
                if (Character < 0x20u || Character == '\\' || Character == ':' ||
                    Character == '?' || Character == '*' || Character == '"' ||
                    Character == '<' || Character == '>' || Character == '|')
                    return false;
            }
            SegmentStart = Index + 1;
        }
        return true;
    }

    bool IsHiddenArtifactPath(const FString& RelativePath)
    {
        const std::string_view Text(
            RelativePath.CStr(), static_cast<std::size_t>(RelativePath.Len()));
        const std::size_t Slash = Text.find_last_of('/');
        const std::string_view FileName = Slash == std::string_view::npos
            ? Text : Text.substr(Slash + 1);
        return FileName.empty() || FileName.front() == '.';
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
            default: return false;
            }
        }
        return false;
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

    bool ReadTextFile(const FString& Path, std::string& OutText, FString* OutError)
    {
        TArray<uint8_t> Bytes;
        if (!FFileSystem::IsRegularFile(Path))
            return SetError(OutError, "A cooked shader catalog is missing.");
        if (!FFileSystem::ReadFile(Path, Bytes, 256ull * 1024ull * 1024ull, OutError))
            return SetError(OutError, "Could not read a cooked shader catalog.");
        OutText.assign(
            reinterpret_cast<const char*>(Bytes.GetData()),
            static_cast<std::size_t>(Bytes.Num()));
        return true;
    }

    std::string RecordKey(const FCookedRecord& Record)
    {
        return std::string(Record.Source.CStr()) + "|"
            + Record.EntryPoint.CStr() + "|"
            + Record.Stage.CStr() + "|"
            + Record.Backend.CStr() + "|"
            + Record.Target.CStr();
    }

    bool ReadCatalogRecords(
        const FString& CatalogPath,
        std::vector<FCookedRecord>& OutRecords,
        FString* OutError)
    {
        OutRecords.clear();
        std::string Json;
        if (!ReadTextFile(CatalogPath, Json, OutError))
            return false;

        const std::size_t VersionKey = Json.find("\"schemaVersion\"");
        if (VersionKey == std::string::npos)
            return SetError(OutError, "The cooked shader catalog is missing its schema version.");
        const std::size_t VersionColon = Json.find(':', VersionKey);
        if (VersionColon == std::string::npos)
            return SetError(OutError, "The cooked shader catalog has a malformed schema version.");
        std::size_t VersionPosition = VersionColon + 1;
        while (VersionPosition < Json.size()
            && (Json[VersionPosition] == ' ' || Json[VersionPosition] == '\t'))
            ++VersionPosition;
        if (VersionPosition >= Json.size() || Json[VersionPosition] != '1')
            return SetError(OutError, "The cooked shader catalog has an unsupported schema version.");

        const std::size_t ShaderArrayKey = Json.find("\"shaders\"");
        if (ShaderArrayKey == std::string::npos)
            return SetError(OutError, "The cooked shader catalog is missing its shaders array.");
        const std::size_t ArrayStart = Json.find('[', ShaderArrayKey);
        if (ArrayStart == std::string::npos)
            return SetError(OutError, "The cooked shader catalog shaders array is malformed.");

        bool bInsideString = false;
        bool bEscaped = false;
        int32_t ObjectDepth = 0;
        std::size_t ObjectStart = std::string::npos;
        bool bClosed = false;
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
                    return SetError(OutError, "The cooked shader catalog is malformed.");
                if (--ObjectDepth == 0 && ObjectStart != std::string::npos)
                {
                    const std::string Object = Json.substr(ObjectStart, Index - ObjectStart + 1);
                    FCookedRecord Record;
                    std::string Source;
                    std::string EntryPoint;
                    std::string Stage;
                    std::string Backend;
                    std::string Target;
                    std::string Binary;
                    std::string Reflection;
                    if (!ReadJsonStringField(Object, "source", Source)
                        || !ReadJsonStringField(Object, "entryPoint", EntryPoint)
                        || !ReadJsonStringField(Object, "stage", Stage)
                        || !ReadJsonStringField(Object, "backend", Backend)
                        || !ReadJsonStringField(Object, "target", Target)
                        || !ReadJsonStringField(Object, "binary", Binary)
                        || !ReadJsonStringField(Object, "reflection", Reflection))
                        return SetError(OutError, "The cooked shader catalog contains an incomplete record.");
                    Record.Source = FString(Source.c_str());
                    Record.EntryPoint = FString(EntryPoint.c_str());
                    Record.Stage = FString(Stage.c_str());
                    Record.Backend = FString(Backend.c_str());
                    Record.Target = FString(Target.c_str());
                    Record.Binary = FString(Binary.c_str());
                    Record.Reflection = FString(Reflection.c_str());
                    OutRecords.push_back(std::move(Record));
                    ObjectStart = std::string::npos;
                }
                continue;
            }
            if (Character == ']' && ObjectDepth == 0)
            {
                bClosed = true;
                break;
            }
        }
        if (!bClosed)
            return SetError(OutError, "The cooked shader catalog shaders array is unterminated.");
        return true;
    }

    bool WriteCatalogFile(
        const FString& CatalogPath,
        const std::vector<FCookedRecord>& Records,
        FString* OutError)
    {
        std::ostringstream Catalog;
        Catalog << "{\n  \"schemaVersion\": 1,\n  \"shaders\": [";
        for (std::size_t Index = 0; Index < Records.size(); ++Index)
        {
            const FCookedRecord& Record = Records[Index];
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
        if (!Records.empty())
            Catalog << "\n  ";
        Catalog << "]\n}\n";
        if (!WriteTextFile(CatalogPath, Catalog.str()))
            return SetError(OutError, "Could not publish the generated shader catalog.");
        return true;
    }

    bool CopyCookedShaderArtifacts(
        const FString& SourceDirectory,
        const FString& DestinationDirectory,
        FString* OutError)
    {
        TArray<FString> RelativeFiles;
        if (!FFileSystem::EnumerateFilesRecursively(
                SourceDirectory, FString(), RelativeFiles, OutError))
            return SetError(OutError, "Could not enumerate the shared engine cooked shader output.");

        for (const FString& RawRelative : RelativeFiles)
        {
            const FString Relative = FString(
                NormalizeRelativePath(RawRelative).c_str());
            if (IsHiddenArtifactPath(Relative)
                || Relative == FString("ShaderCatalog.json"))
                continue;
            if (!IsSafeRelativePath(Relative))
                return SetError(OutError, "A cooked engine shader artifact has an invalid relative path.");

            const FString SourceFile = FPaths::Combine(SourceDirectory, RawRelative);
            const FString DestinationFile = FPaths::Combine(DestinationDirectory, Relative);
            if (FFileSystem::IsRegularFile(DestinationFile))
                return SetError(OutError, "A project shader artifact collides with a shared engine shader artifact.");

            uint64_t Size = 0;
            TArray<uint8_t> Bytes;
            if (!FFileSystem::GetFileSize(SourceFile, Size, OutError)
                || !FFileSystem::ReadFile(SourceFile, Bytes, 512ull * 1024ull * 1024ull, OutError)
                || !FFileSystem::WriteFileAtomically(DestinationFile, Bytes, OutError))
                return SetError(OutError, "Could not merge shared engine cooked shader artifacts.");
        }
        return true;
    }

    bool MergeEngineCookedShaders(
        const FString& ProjectCookedDirectory,
        const FString& EngineCookedDirectory,
        std::vector<FCookedRecord>& ProjectRecords,
        FString* OutError)
    {
        if (EngineCookedDirectory.IsEmpty())
            return true;
        if (!FFileSystem::IsDirectory(EngineCookedDirectory))
            return SetError(OutError, "The shared Engine cooked shader directory does not exist.");

        FString CanonicalProject;
        FString CanonicalEngine;
        if (!FFileSystem::GetCanonicalPath(ProjectCookedDirectory, CanonicalProject, OutError)
            || !FFileSystem::GetCanonicalPath(EngineCookedDirectory, CanonicalEngine, OutError))
            return SetError(OutError, "Could not resolve cooked shader directories.");
        if (CanonicalProject == CanonicalEngine)
            return true;

        std::vector<FCookedRecord> EngineRecords;
        const FString EngineCatalogPath = FPaths::Combine(
            EngineCookedDirectory, FString("ShaderCatalog.json"));
        if (!ReadCatalogRecords(EngineCatalogPath, EngineRecords, OutError))
            return false;

        if (!CopyCookedShaderArtifacts(
                EngineCookedDirectory, ProjectCookedDirectory, OutError))
            return false;

        std::set<std::string> Keys;
        for (const FCookedRecord& Record : ProjectRecords)
        {
            if (!Keys.insert(RecordKey(Record)).second)
                return SetError(OutError, "Cooked shader output contains duplicate entry-point records.");
        }
        for (const FCookedRecord& Record : EngineRecords)
        {
            if (!Keys.insert(RecordKey(Record)).second)
                return SetError(OutError, "A project shader collides with a shared engine shader entry point.");
        }

        std::vector<FCookedRecord> Combined;
        Combined.reserve(EngineRecords.size() + ProjectRecords.size());
        for (const FCookedRecord& Record : EngineRecords)
            Combined.push_back(Record);
        for (const FCookedRecord& Record : ProjectRecords)
            Combined.push_back(Record);
        ProjectRecords = std::move(Combined);
        return true;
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

    bool CookShaderSources(
        const FShaderProjectCookDesc& Desc,
        const TArray<FString>& RelativeSources,
        const FString& CookedShaderDirectory,
        const std::string& SourceIdentityPrefix,
        std::vector<FCookedRecord>& CookedRecords,
        TArray<FString>& Dependencies,
        FString* OutError)
    {
        TArray<FString> IncludeDirectories = Desc.IncludeDirectories;
        AddUniquePath(IncludeDirectories, Desc.SourceDirectory);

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
                    CookedRecords.push_back(std::move(Record));
                }
            }
        }
        return true;
    }
}

bool FShaderProjectCooker::CookProject(
    const FShaderProjectCookDesc& Desc,
    FString* OutError)
{
    ClearError(OutError);
    const auto CookStartTime = std::chrono::steady_clock::now();
    if (Desc.OutputDirectory.IsEmpty()
        || Desc.CookedShaderDirectory.IsEmpty()
        || Desc.StampFilePath.IsEmpty() || Desc.DependencyFilePath.IsEmpty())
        return SetError(OutError, "Shader cooking requires output, cooked-output, stamp, and dependency paths.");

    if (!Desc.bPackage)
    {
        if (Desc.SourceDirectory.IsEmpty() || !FFileSystem::IsDirectory(Desc.SourceDirectory))
            return SetError(OutError, "The project's shader source directory does not exist.");
    }
    else
    {
        if (Desc.ProjectName.IsEmpty())
            return SetError(OutError, "Content packaging requires a project name.");
        if (Desc.SourceContentDirectory.IsEmpty())
            return SetError(OutError, "Content packaging requires a source content directory.");
    }

    const std::string SourceIdentityPrefix =
        NormalizeRelativePath(Desc.SourceIdentityPrefix);
    if (!SourceIdentityPrefix.empty()
        && !IsSafeIdentityPrefix(SourceIdentityPrefix))
    {
        return SetError(OutError, "The shader source identity prefix is not a safe relative path.");
    }

    if (Desc.Backends.IsEmpty())
        return SetError(OutError, "The project does not declare any shader cooking backends.");

    const FString CookedShaderDirectory = Desc.CookedShaderDirectory;
    if (FFileSystem::IsDirectory(CookedShaderDirectory))
    {
        if (!FFileSystem::RemoveDirectoryTree(CookedShaderDirectory, OutError))
            return SetError(OutError, "Could not clean the cooked shader staging directory.");
    }
    if (!FFileSystem::CreateDirectoryTree(CookedShaderDirectory, OutError))
        return SetError(OutError, "Could not create the cooked shader staging directory.");

    TArray<FString> RelativeSources;
    if (!Desc.SourceDirectory.IsEmpty() && FFileSystem::IsDirectory(Desc.SourceDirectory))
    {
        if (!FFileSystem::EnumerateFilesRecursively(
                Desc.SourceDirectory, FString(".slang"), RelativeSources, OutError))
            return SetError(OutError, "Could not completely enumerate the project's Slang shader sources.");
    }
    else if (!Desc.bPackage)
    {
        return SetError(OutError, "The project's shader source directory does not exist.");
    }

    TELOS_LOG(LogCore, Info,
        "[Shaders] Found {} Slang source files for {} target backends.",
        RelativeSources.Num(), Desc.Backends.Num());

    std::vector<FCookedRecord> CookedRecords;
    TArray<FString> Dependencies;
    if (!CookShaderSources(
            Desc,
            RelativeSources,
            CookedShaderDirectory,
            SourceIdentityPrefix,
            CookedRecords,
            Dependencies,
            OutError))
        return false;

    if (Desc.bPackage)
    {
        if (!MergeEngineCookedShaders(
                CookedShaderDirectory,
                Desc.EngineCookedShaderDirectory,
                CookedRecords,
                OutError))
            return false;
    }

    const FString CatalogPath =
        FPaths::Combine(CookedShaderDirectory, FString("ShaderCatalog.json"));
    if (!WriteCatalogFile(CatalogPath, CookedRecords, OutError))
        return false;

    FString DependencyTarget = Desc.StampFilePath;
    if (Desc.bPackage)
    {
        const FString PackagePath =
            Desc.PackagePath.IsEmpty() ? FString("/Project") : Desc.PackagePath;
        const FString OutputContentDirectory = FPaths::Combine(
            Desc.OutputDirectory, FString("Content"));
        DependencyTarget = FPaths::Combine(
            OutputContentDirectory, FString(ContentManifestFileName));

        FContentPackageResult PackageResult;
        FString BuildError;
        if (!FContentPackageBuilder::Build(
                Desc.SourceContentDirectory,
                CookedShaderDirectory,
                Desc.OutputDirectory,
                Desc.ProjectName,
                PackagePath,
                &PackageResult,
                &BuildError))
        {
            if (OutError && !BuildError.IsEmpty())
                *OutError = BuildError;
            return false;
        }
        TELOS_LOG(LogCore, Info,
            "[Shaders] Packaged {} content entries into {} archives under '{}'.",
            PackageResult.EntryCount, PackageResult.Archives.Num(),
            OutputContentDirectory.CStr());
    }

    if (!WriteDependencyFile(Desc.DependencyFilePath, DependencyTarget, Dependencies))
        return SetError(OutError, "Could not publish the shader cook dependency file.");

    if (!WriteTextFile(Desc.StampFilePath, "shadercook-complete\n"))
        return SetError(OutError, "Could not publish the shader cook completion stamp.");

    const int64_t TotalCookMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - CookStartTime).count();
    TELOS_LOG(LogCore, Info,
        "[Shaders] Cooked {} shader entry-point/backend combinations into '{}' in {} ms.",
        static_cast<uint32_t>(CookedRecords.size()), CookedShaderDirectory.CStr(),
        TotalCookMilliseconds);
    return true;
}
