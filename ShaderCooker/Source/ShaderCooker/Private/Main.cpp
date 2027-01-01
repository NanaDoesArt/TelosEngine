#include "Core.h"
#include "Rendering/ShaderProjectCooker.h"

// ShaderCooker is a standalone host executable rather than a runtime module.
// Its public API exchanges FString/TArray with Engine::Shaders.dll, so it must
 // use the same process-wide mimalloc-backed allocation operators as the modules.
TELOS_MODULE_ALLOCATORS

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace
{
    struct FOptions
    {
        std::string SourceRoot;
        std::string SourceIdentityPrefix;
        std::string ProjectRoot;
        std::string OutputRoot;
        std::string CookedOutput;
        std::string DependencyFile;
        std::string StampFile;
        std::string ProjectName;
        std::string SourceContent;
        std::string PackagePath = "/Project";
        std::string EngineCooked;
        bool bPackage = false;
        std::vector<std::string> Backends;
        std::vector<std::string> IncludeDirectories;
        std::vector<std::string> Definitions;
    };

    void PrintUsage()
    {
        std::cout
            << "Telos ShaderCooker\n"
            << "Discover and cook every Slang shader entry point in a project.\n\n"
            << "Required:\n"
            << "  --project-root <Project>\n"
            << "  --output-root <Build/Binaries/Config/Project>\n"
            << "  --cooked-output <Intermediate/.../Shaders>\n"
            << "  --depfile <shader-cook.d>\n"
            << "  --stamp <shader-cook.stamp>\n"
            << "  --backend <Vulkan|Direct3D11|Direct3D12|Metal|OpenGL> (repeatable)\n\n"
            << "Cook-only input:\n"
            << "  --source-root <Project/Content/Shaders>\n\n"
            << "Packaging mode:\n"
            << "  --package\n"
            << "  --source-root <Project/Content/Shaders> (optional; missing means no project shaders)\n"
            << "  --source-content <Project/Content>\n"
            << "  --project-name <Project>\n"
            << "  --package-path </Project> (default /Project)\n"
            << "  --engine-cooked <shared Engine cooked shader staging directory>\n\n"
            << "Optional:\n"
            << "  --source-prefix <identity/path>\n"
            << "Optional (repeatable):\n"
            << "  --include <directory>\n"
            << "  --define <name[=value]>\n"
            << "  --help\n";
    }

    bool ReadValue(int32_t& Index, int32_t Count, char** Values,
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

            if (Argument == "--package")
            {
                OutOptions.bPackage = true;
                continue;
            }

            std::string* Destination = nullptr;
            if (Argument == "--source-root") Destination = &OutOptions.SourceRoot;
            else if (Argument == "--source-prefix") Destination = &OutOptions.SourceIdentityPrefix;
            else if (Argument == "--project-root") Destination = &OutOptions.ProjectRoot;
            else if (Argument == "--output-root") Destination = &OutOptions.OutputRoot;
            else if (Argument == "--cooked-output") Destination = &OutOptions.CookedOutput;
            else if (Argument == "--depfile") Destination = &OutOptions.DependencyFile;
            else if (Argument == "--stamp") Destination = &OutOptions.StampFile;
            else if (Argument == "--project-name") Destination = &OutOptions.ProjectName;
            else if (Argument == "--source-content") Destination = &OutOptions.SourceContent;
            else if (Argument == "--package-path") Destination = &OutOptions.PackagePath;
            else if (Argument == "--engine-cooked") Destination = &OutOptions.EngineCooked;
            else if (Argument == "--backend")
            {
                std::string Value;
                if (!ReadValue(Index, Count, Values, Value))
                {
                    std::cerr << "Missing value for --backend\n";
                    return false;
                }
                OutOptions.Backends.push_back(std::move(Value));
                continue;
            }
            else if (Argument == "--include")
            {
                std::string Value;
                if (!ReadValue(Index, Count, Values, Value))
                {
                    std::cerr << "Missing value for --include\n";
                    return false;
                }
                OutOptions.IncludeDirectories.push_back(std::move(Value));
                continue;
            }
            else if (Argument == "--define")
            {
                std::string Value;
                if (!ReadValue(Index, Count, Values, Value))
                {
                    std::cerr << "Missing value for --define\n";
                    return false;
                }
                OutOptions.Definitions.push_back(std::move(Value));
                continue;
            }
            else
            {
                std::cerr << "Unknown argument: " << Argument << "\n";
                return false;
            }

            if (!ReadValue(Index, Count, Values, *Destination))
            {
                std::cerr << "Missing value for " << Argument << "\n";
                return false;
            }
        }

        const bool bMissingCookInputs = !OutOptions.bPackage && OutOptions.SourceRoot.empty();
        const bool bMissingPackageInputs = OutOptions.bPackage
            && (OutOptions.SourceContent.empty() || OutOptions.ProjectName.empty()
                || OutOptions.PackagePath.empty());
        if (bMissingCookInputs || bMissingPackageInputs || OutOptions.ProjectRoot.empty()
            || OutOptions.OutputRoot.empty() || OutOptions.CookedOutput.empty()
            || OutOptions.DependencyFile.empty() || OutOptions.StampFile.empty()
            || OutOptions.Backends.empty())
        {
            std::cerr << "Missing required project shader-cooking arguments.\n";
            PrintUsage();
            return false;
        }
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
        else if (Normalized == "metal")
            OutBackend = EShaderCompilerBackend::Metal;
        else if (Normalized == "opengl") OutBackend = EShaderCompilerBackend::OpenGL;
        else
        {
            std::cerr << "Unsupported shader backend: " << Value
                      << ". Supported backends are Vulkan, Direct3D11, Direct3D12, Metal, and OpenGL.\n";
            return false;
        }
        return true;
    }
}

int main(int argc, char** argv)
{
    FOptions Options;
    if (!ParseArguments(argc, argv, Options))
    {
        for (int32_t Index = 1; Index < argc; ++Index)
            if (std::string(argv[Index]) == "--help" || std::string(argv[Index]) == "-h")
                return 0;
        return 2;
    }

    FShaderProjectCookDesc Desc;
    Desc.SourceDirectory = FString(Options.SourceRoot.c_str());
    Desc.SourceIdentityPrefix = FString(Options.SourceIdentityPrefix.c_str());
    Desc.ProjectDirectory = FString(Options.ProjectRoot.c_str());
    Desc.OutputDirectory = FString(Options.OutputRoot.c_str());
    Desc.CookedShaderDirectory = FString(Options.CookedOutput.c_str());
    Desc.DependencyFilePath = FString(Options.DependencyFile.c_str());
    Desc.StampFilePath = FString(Options.StampFile.c_str());
    Desc.bPackage = Options.bPackage;
    Desc.SourceContentDirectory = FString(Options.SourceContent.c_str());
    Desc.ProjectName = FString(Options.ProjectName.c_str());
    Desc.PackagePath = FString(Options.PackagePath.c_str());
    Desc.EngineCookedShaderDirectory = FString(Options.EngineCooked.c_str());

    for (const std::string& BackendName : Options.Backends)
    {
        EShaderCompilerBackend Backend;
        if (!ParseBackend(BackendName, Backend))
            return 2;

        bool bAlreadyAdded = false;
        for (EShaderCompilerBackend Existing : Desc.Backends)
            bAlreadyAdded = bAlreadyAdded || Existing == Backend;
        if (!bAlreadyAdded)
            Desc.Backends.Add(Backend);
    }
    for (const std::string& IncludeDirectory : Options.IncludeDirectories)
        Desc.IncludeDirectories.Add(FString(IncludeDirectory.c_str()));
    for (const std::string& Definition : Options.Definitions)
        Desc.Definitions.Add(FString(Definition.c_str()));

    FString Error;
    if (!FShaderProjectCooker::CookProject(Desc, &Error))
    {
        std::cerr << "Shader cooking failed: "
                  << (Error.IsEmpty() ? "unknown error" : Error.CStr()) << "\n";
        return 1;
    }
    return 0;
}
