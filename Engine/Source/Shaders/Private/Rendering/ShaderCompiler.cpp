#include "Rendering/ShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

namespace
{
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

bool FShaderCompiler::CompileToIntermediate(const FShaderCompileDesc& Desc)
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
    Arguments.Add("-entry");
    Arguments.Add(Desc.EntryPoint);
    Arguments.Add("-stage");
    Arguments.Add(GetStageName(Desc.Stage));
    Arguments.Add("-o");
    Arguments.Add(FString(OutputPath.string().c_str()));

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
        return false;
    }

    Error.clear();
    if (!fs::is_regular_file(OutputPath, Error) || Error
        || fs::file_size(OutputPath, Error) == 0 || Error)
    {
        TELOS_LOG(LogCore, Error, "[Shaders] Slang produced no intermediate source.");
        fs::remove(OutputPath, Error);
        return false;
    }
    return true;
}

bool FShaderCompiler::CompileProgramToIntermediate(
    const FShaderCompileDesc& VertexDesc,
    const FShaderCompileDesc& FragmentDesc)
{
    if (VertexDesc.Stage != EShaderStage::Vertex
        || FragmentDesc.Stage != EShaderStage::Fragment
        || VertexDesc.IntermediateTarget != FragmentDesc.IntermediateTarget
        || VertexDesc.IntermediateProfile != FragmentDesc.IntermediateProfile
        || VertexDesc.SlangCompilerPath != FragmentDesc.SlangCompilerPath
        || VertexDesc.OutputPath == FragmentDesc.OutputPath)
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] Vertex and fragment stages must use distinct outputs and the same Slang target.");
        return false;
    }

    if (!CompileToIntermediate(VertexDesc))
    {
        return false;
    }
    if (!CompileToIntermediate(FragmentDesc))
    {
        std::error_code Error;
        std::filesystem::remove(VertexDesc.OutputPath.CStr(), Error);
        return false;
    }
    return true;
}
