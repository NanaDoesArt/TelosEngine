#include "Rendering/ShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <filesystem>
#include <system_error>

namespace
{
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

    bool RunCompiler(
        const FString& Executable,
        const TArray<FString>& Arguments,
        const FString& WorkingDirectory,
        const char* CompilerName)
    {
        int32_t ReturnCode = -1;
        if (!FPlatformProcess::ExecProcess(Executable, Arguments, WorkingDirectory, ReturnCode))
        {
            TELOS_LOG(LogCore, Error,
                "[ShaderCompiler] Failed to start {} at '{}'.",
                CompilerName, Executable.CStr());
            return false;
        }

        if (ReturnCode != 0)
        {
            TELOS_LOG(LogCore, Error,
                "[ShaderCompiler] {} failed with exit code {}.",
                CompilerName, ReturnCode);
            return false;
        }

        return true;
    }
}

bool FShaderCompileDesc::IsValid() const
{
    const char* StageName = GetStageName(Stage);
    if (!StageName
        || SourcePath.IsEmpty()
        || EntryPoint.IsEmpty()
        || OutputPath.IsEmpty()
        || SlangCompilerPath.IsEmpty()
        || BGFXShaderCompilerPath.IsEmpty()
        || SlangProfile.IsEmpty()
        || BGFXPlatform.IsEmpty()
        || BGFXProfile.IsEmpty())
    {
        return false;
    }

    return std::filesystem::path(SourcePath.CStr()).extension() == ".slang";
}

bool FShaderCompiler::CompileToBGFXBinary(const FShaderCompileDesc& Desc)
{
    if (!Desc.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[ShaderCompiler] Invalid shader compilation description.");
        return false;
    }

    namespace fs = std::filesystem;
    std::error_code Error;

    const fs::path SourcePath(Desc.SourcePath.CStr());
    const fs::path OutputPath(Desc.OutputPath.CStr());
    const fs::path IntermediatePath = OutputPath.string() + ".slang.glsl";

    if (!fs::is_regular_file(SourcePath, Error) || Error)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Slang source does not exist: '{}'.", Desc.SourcePath.CStr());
        return false;
    }

    Error.clear();
    if (!OutputPath.parent_path().empty())
    {
        fs::create_directories(OutputPath.parent_path(), Error);
        if (Error)
        {
            TELOS_LOG(LogCore, Error,
                "[ShaderCompiler] Could not create output directory '{}'.",
                OutputPath.parent_path().string().c_str());
            return false;
        }
    }

    // Remove stale outputs first so a failed compiler invocation can never leave
    // a previous successful binary looking like the result of this compilation.
    fs::remove(OutputPath, Error);
    Error.clear();
    fs::remove(IntermediatePath, Error);
    Error.clear();

    const char* StageName = GetStageName(Desc.Stage);
    TArray<FString> SlangArguments;
    SlangArguments.Add(Desc.SourcePath);
    SlangArguments.Add("-target");
    SlangArguments.Add("glsl");
    SlangArguments.Add("-profile");
    SlangArguments.Add(Desc.SlangProfile);
    SlangArguments.Add("-entry");
    SlangArguments.Add(Desc.EntryPoint);
    SlangArguments.Add("-stage");
    SlangArguments.Add(StageName);
    SlangArguments.Add("-o");
    SlangArguments.Add(FString(IntermediatePath.string().c_str()));

    for (const FString& IncludeDirectory : Desc.IncludeDirectories)
    {
        SlangArguments.Add("-I");
        SlangArguments.Add(IncludeDirectory);
    }

    for (const FString& Definition : Desc.Definitions)
    {
        SlangArguments.Add("-D");
        SlangArguments.Add(Definition);
    }

    if (!RunCompiler(
        Desc.SlangCompilerPath,
        SlangArguments,
        Desc.WorkingDirectory,
        "Slang"))
    {
        if (!Desc.bKeepIntermediate)
        {
            fs::remove(IntermediatePath, Error);
        }
        return false;
    }

    Error.clear();
    if (!fs::is_regular_file(IntermediatePath, Error) || Error
        || fs::file_size(IntermediatePath, Error) == 0 || Error)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Slang did not produce GLSL output for '{}'.",
            Desc.SourcePath.CStr());
        if (!Desc.bKeepIntermediate)
        {
            fs::remove(IntermediatePath, Error);
        }
        return false;
    }

    TArray<FString> BGFXArguments;
    BGFXArguments.Add("--raw");
    BGFXArguments.Add("-f");
    BGFXArguments.Add(FString(IntermediatePath.string().c_str()));
    BGFXArguments.Add("--type");
    BGFXArguments.Add(StageName);
    BGFXArguments.Add("--platform");
    BGFXArguments.Add(Desc.BGFXPlatform);
    BGFXArguments.Add("-p");
    BGFXArguments.Add(Desc.BGFXProfile);
    BGFXArguments.Add("-o");
    BGFXArguments.Add(Desc.OutputPath);

    const bool bPackaged = RunCompiler(
        Desc.BGFXShaderCompilerPath,
        BGFXArguments,
        Desc.WorkingDirectory,
        "BGFX shaderc");

    if (!Desc.bKeepIntermediate)
    {
        fs::remove(IntermediatePath, Error);
    }

    if (!bPackaged)
    {
        fs::remove(OutputPath, Error);
        return false;
    }

    Error.clear();
    if (!fs::is_regular_file(OutputPath, Error) || Error
        || fs::file_size(OutputPath, Error) == 0 || Error)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] BGFX shaderc did not produce a shader binary for '{}'.",
            Desc.SourcePath.CStr());
        fs::remove(OutputPath, Error);
        return false;
    }

    return true;
}
