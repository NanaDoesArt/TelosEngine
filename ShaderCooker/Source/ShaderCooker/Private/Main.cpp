#include "Shaders.h"
#include "Misc/FileSystem.h"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{
    struct FOptions
    {
        std::string Source;
        std::string EntryPoint;
        std::string Stage;
        std::string Backend;
        std::string Output;
        std::string DependencyFile;
        std::string Metadata;
        std::string WorkingDirectory;
        std::string SlangCompiler;
        std::vector<std::string> IncludeDirectories;
        std::vector<std::string> Definitions;
    };

    void PrintUsage()
    {
        std::cout
            << "Telos ShaderCooker\n"
            << "Compile one Slang entry point through Engine::Shaders.\n\n"
            << "Required:\n"
            << "  --source <file.slang>\n"
            << "  --stage <vertex|fragment|compute>\n"
            << "  --entry <entry-point>\n"
            << "  --backend <Vulkan|Direct3D11|Direct3D12|Metal|OpenGL>\n"
            << "  --output <cooked-binary>\n\n"
            << "Optional (repeatable where noted):\n"
            << "  --include <directory>\n"
            << "  --define <name[=value]>\n"
            << "  --working-directory <directory>\n"
            << "  --depfile <make-dependency-file>\n"
            << "  --metadata <metadata-json>\n"
            << "  --slangc <compiler-path>\n"
            << "  --help\n";
    }

    bool ReadOptionValue(int32_t& Index, int32_t Count, char** Values,
        std::string& OutValue)
    {
        if (Index + 1 >= Count)
            return false;
        OutValue = Values[++Index];
        return !OutValue.empty();
    }

    bool ParseArguments(int32_t Count, char** Values, FOptions& OutOptions)
    {
        for (int32_t Index = 1; Index < Count; ++Index)
        {
            const std::string Argument = Values[Index];
            if (Argument == "--help" || Argument == "-h")
            {
                PrintUsage();
                return false;
            }

            std::string* Destination = nullptr;
            if (Argument == "--source") Destination = &OutOptions.Source;
            else if (Argument == "--entry") Destination = &OutOptions.EntryPoint;
            else if (Argument == "--stage") Destination = &OutOptions.Stage;
            else if (Argument == "--backend") Destination = &OutOptions.Backend;
            else if (Argument == "--output") Destination = &OutOptions.Output;
            else if (Argument == "--depfile") Destination = &OutOptions.DependencyFile;
            else if (Argument == "--metadata") Destination = &OutOptions.Metadata;
            else if (Argument == "--working-directory") Destination = &OutOptions.WorkingDirectory;
            else if (Argument == "--slangc") Destination = &OutOptions.SlangCompiler;
            else if (Argument == "--include")
            {
                std::string Value;
                if (!ReadOptionValue(Index, Count, Values, Value))
                    return false;
                OutOptions.IncludeDirectories.push_back(std::move(Value));
                continue;
            }
            else if (Argument == "--define")
            {
                std::string Value;
                if (!ReadOptionValue(Index, Count, Values, Value))
                    return false;
                OutOptions.Definitions.push_back(std::move(Value));
                continue;
            }
            else
            {
                std::cerr << "Unknown argument: " << Argument << "\n";
                return false;
            }

            if (!ReadOptionValue(Index, Count, Values, *Destination))
            {
                std::cerr << "Missing value for " << Argument << "\n";
                return false;
            }
        }

        if (OutOptions.Source.empty() || OutOptions.EntryPoint.empty()
            || OutOptions.Stage.empty() || OutOptions.Backend.empty()
            || OutOptions.Output.empty())
        {
            std::cerr << "Missing required shader compilation arguments.\n";
            PrintUsage();
            return false;
        }
        if (OutOptions.Metadata.empty())
            OutOptions.Metadata = OutOptions.Output + ".meta.json";
        return true;
    }

    bool ParseStage(const std::string& Value, EShaderStage& OutStage)
    {
        std::string Normalized = Value;
        for (char& Character : Normalized)
            Character = static_cast<char>(std::tolower(static_cast<unsigned char>(Character)));

        if (Normalized == "vertex") OutStage = EShaderStage::Vertex;
        else if (Normalized == "fragment" || Normalized == "pixel")
            OutStage = EShaderStage::Fragment;
        else if (Normalized == "compute") OutStage = EShaderStage::Compute;
        else return false;
        return true;
    }

    bool ParseBackend(const std::string& Value, EShaderCompilerBackend& OutBackend)
    {
        std::string Normalized;
        for (char Character : Value)
        {
            if (Character == '_' || Character == '-')
                continue;
            Normalized.push_back(static_cast<char>(
                std::tolower(static_cast<unsigned char>(Character))));
        }

        if (Normalized == "vulkan") OutBackend = EShaderCompilerBackend::Vulkan;
        else if (Normalized == "direct3d11" || Normalized == "d3d11")
            OutBackend = EShaderCompilerBackend::Direct3D11;
        else if (Normalized == "direct3d12" || Normalized == "d3d12")
            OutBackend = EShaderCompilerBackend::Direct3D12;
        else if (Normalized == "metal") OutBackend = EShaderCompilerBackend::Metal;
        else if (Normalized == "opengl") OutBackend = EShaderCompilerBackend::OpenGL;
        else if (Normalized == "opengles") OutBackend = EShaderCompilerBackend::OpenGLES;
        else return false;
        return true;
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

    const char* GetStageName(EShaderStage Stage)
    {
        switch (Stage)
        {
        case EShaderStage::Vertex: return "Vertex";
        case EShaderStage::Fragment: return "Fragment";
        case EShaderStage::Compute: return "Compute";
        default: return "Unknown";
        }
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

    bool WriteTextFile(const std::string& Path, const std::string& Content)
    {
        if (Content.size() > static_cast<std::size_t>(TArray<uint8_t>::MaxSize))
            return false;

        TArray<uint8_t> Bytes;
        Bytes.SetNum(static_cast<int32_t>(Content.size()));
        if (!Content.empty())
            std::memcpy(Bytes.GetData(), Content.data(), Content.size());
        return FFileSystem::WriteFileAtomically(FString(Path.c_str()), Bytes);
    }

    bool WriteMetadata(const FOptions& Options,
        EShaderCompilerBackend Backend, EShaderStage Stage,
        const FShaderCompileDesc& CompileDesc,
        const FShaderStageReflection& Reflection)
    {
        std::ostringstream Json;
        Json << "{\n"
             << "  \"schemaVersion\": 1,\n"
             << "  \"backend\": \"" << GetBackendName(Backend) << "\",\n"
             << "  \"target\": \"" << EscapeJson(std::string(CompileDesc.Target.CStr())) << "\",\n"
             << "  \"profile\": \"" << EscapeJson(std::string(CompileDesc.Profile.CStr())) << "\",\n"
             << "  \"stage\": \"" << GetStageName(Stage) << "\",\n"
             << "  \"entryPoint\": \"" << EscapeJson(Options.EntryPoint) << "\",\n"
             << "  \"source\": \"" << EscapeJson(Options.Source) << "\",\n"
             << "  \"output\": \"" << EscapeJson(Options.Output) << "\",\n"
             << "  \"dependencies\": [";

        for (int32_t Index = 0; Index < Reflection.Dependencies.Num(); ++Index)
        {
            if (Index != 0)
                Json << ", ";
            Json << "\"" << EscapeJson(std::string(Reflection.Dependencies[Index].CStr())) << "\"";
        }
        Json << "]\n}\n";
        return WriteTextFile(Options.Metadata, Json.str());
    }
}

int main(int argc, char** argv)
{
    FOptions Options;
    if (!ParseArguments(argc, argv, Options))
        return argc > 1 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")
            ? 0 : 2;

    EShaderStage Stage;
    if (!ParseStage(Options.Stage, Stage))
    {
        std::cerr << "Unsupported shader stage: " << Options.Stage << "\n";
        return 2;
    }

    EShaderCompilerBackend Backend;
    if (!ParseBackend(Options.Backend, Backend))
    {
        std::cerr << "Unsupported shader backend: " << Options.Backend << "\n";
        return 2;
    }

    FShaderCompileDesc CompileDesc;
    CompileDesc.SourcePath = FString(Options.Source.c_str());
    CompileDesc.EntryPoint = FString(Options.EntryPoint.c_str());
    CompileDesc.Stage = Stage;
    CompileDesc.OutputPath = FString(Options.Output.c_str());
    CompileDesc.DependencyFilePath = FString(Options.DependencyFile.c_str());
    CompileDesc.WorkingDirectory = FString(Options.WorkingDirectory.c_str());
    CompileDesc.SlangCompilerPath = FString(Options.SlangCompiler.c_str());
    CompileDesc.bKeepReflectionJson = true;
    CompileDesc.bKeepDependencyFile = true;
    for (const std::string& Include : Options.IncludeDirectories)
        CompileDesc.IncludeDirectories.Add(FString(Include.c_str()));
    for (const std::string& Definition : Options.Definitions)
        CompileDesc.Definitions.Add(FString(Definition.c_str()));

    if (!FShaderCompiler::ConfigureCompileTarget(Backend, CompileDesc))
        return 1;

    FFileSystem::RemoveFile(FString(Options.Metadata.c_str()));
    FShaderStageReflection Reflection;
    if (!FShaderCompiler::CompileToTarget(CompileDesc, nullptr, &Reflection))
    {
        std::cerr << "Shader compilation failed: " << Options.Source
                  << " (" << Options.EntryPoint << ")\n";
        return 1;
    }

    if (!WriteMetadata(Options, Backend, Stage, CompileDesc, Reflection))
    {
        std::cerr << "Could not write shader metadata: " << Options.Metadata << "\n";
        FFileSystem::RemoveFile(CompileDesc.OutputPath);
        FFileSystem::RemoveFile(FString((Options.Output + ".reflection.json").c_str()));
        if (!Options.DependencyFile.empty())
            FFileSystem::RemoveFile(CompileDesc.DependencyFilePath);
        return 1;
    }

    std::cout << "Cooked " << Options.Source << " [" << GetStageName(Stage)
              << "/" << GetBackendName(Backend) << "] -> " << Options.Output << "\n";
    return 0;
}
