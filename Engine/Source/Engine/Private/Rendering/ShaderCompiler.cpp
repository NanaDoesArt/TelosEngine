#include "Rendering/ShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <filesystem>
#include <fstream>
#include <limits>
#include <system_error>
#include <vector>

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


    char GetBGFXStagePrefix(EShaderStage Stage)
    {
        switch (Stage)
        {
        case EShaderStage::Vertex: return 'V';
        case EShaderStage::Fragment: return 'F';
        case EShaderStage::Compute: return 'C';
        default: return '\0';
        }
    }

    bool HasBGFXShaderSignature(const std::filesystem::path& Path, EShaderStage Stage)
    {
        std::ifstream Stream(Path, std::ios::binary);
        char Signature[3]{};
        Stream.read(Signature, sizeof(Signature));
        return Stream.gcount() == sizeof(Signature)
            && Signature[0] == GetBGFXStagePrefix(Stage)
            && Signature[1] == 'S'
            && Signature[2] == 'H';
    }

    bool ReadBGFXShaderBinary(
        const FString& Path,
        EShaderStage Stage,
        TArray<uint8_t>& OutBytes)
    {
        std::ifstream Stream(Path.CStr(), std::ios::binary | std::ios::ate);
        if (!Stream)
        {
            return false;
        }

        const std::streamoff Size = Stream.tellg();
        if (Size <= 4 || static_cast<uint64_t>(Size) > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        {
            return false;
        }

        Stream.seekg(0, std::ios::beg);
        std::vector<uint8_t> Bytes(static_cast<size_t>(Size));
        if (!Stream.read(reinterpret_cast<char*>(Bytes.data()), static_cast<std::streamsize>(Size)))
        {
            return false;
        }

        if (Bytes[0] != static_cast<uint8_t>(GetBGFXStagePrefix(Stage))
            || Bytes[1] != static_cast<uint8_t>('S')
            || Bytes[2] != static_cast<uint8_t>('H'))
        {
            return false;
        }

        OutBytes.Empty(static_cast<int32_t>(Bytes.size()));
        for (uint8_t Byte : Bytes)
        {
            OutBytes.Add(Byte);
        }
        return true;
    }

    bool RunCompiler(
        const FString& Executable,
        const TArray<FString>& Arguments,
        const FString& WorkingDirectory,
        const char* CompilerName)
    {
        std::error_code Error;
        const std::filesystem::path AbsoluteExecutable =
            std::filesystem::absolute(Executable.CStr(), Error);
        if (Error)
        {
            TELOS_LOG(LogCore, Error,
                "[ShaderCompiler] Could not resolve {} executable '{}'.",
                CompilerName, Executable.CStr());
            return false;
        }

        int32_t ReturnCode = -1;
        if (!FPlatformProcess::ExecProcess(
            FString(AbsoluteExecutable.string().c_str()), Arguments, WorkingDirectory, ReturnCode))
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

    fs::path SourcePath = fs::absolute(fs::path(Desc.SourcePath.CStr()), Error);
    if (Error)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Could not resolve Slang source path '{}'.", Desc.SourcePath.CStr());
        return false;
    }

    fs::path OutputPath = fs::absolute(fs::path(Desc.OutputPath.CStr()), Error);
    if (Error)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Could not resolve shader output path '{}'.", Desc.OutputPath.CStr());
        return false;
    }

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
    SlangArguments.Add(FString(SourcePath.string().c_str()));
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
    BGFXArguments.Add(FString(OutputPath.string().c_str()));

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
        || fs::file_size(OutputPath, Error) <= 4 || Error
        || !HasBGFXShaderSignature(OutputPath, Desc.Stage))
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] BGFX shaderc did not produce a valid {} shader binary for '{}'.",
            StageName, Desc.SourcePath.CStr());
        fs::remove(OutputPath, Error);
        return false;
    }

    return true;
}

bool FShaderCompiler::CompileProgramToBGFXBinaries(
    const FShaderCompileDesc& VertexDesc,
    const FShaderCompileDesc& FragmentDesc)
{
    if (VertexDesc.Stage != EShaderStage::Vertex
        || FragmentDesc.Stage != EShaderStage::Fragment
        || VertexDesc.BGFXPlatform != FragmentDesc.BGFXPlatform
        || VertexDesc.BGFXProfile != FragmentDesc.BGFXProfile
        || VertexDesc.SlangProfile != FragmentDesc.SlangProfile
        || VertexDesc.SlangCompilerPath != FragmentDesc.SlangCompilerPath
        || VertexDesc.BGFXShaderCompilerPath != FragmentDesc.BGFXShaderCompilerPath
        || VertexDesc.OutputPath == FragmentDesc.OutputPath)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Vertex and fragment descriptions must use distinct outputs and the same BGFX target.");
        return false;
    }

    if (!CompileToBGFXBinary(VertexDesc))
    {
        return false;
    }

    if (!CompileToBGFXBinary(FragmentDesc))
    {
        std::error_code Error;
        const std::filesystem::path VertexOutput = std::filesystem::absolute(VertexDesc.OutputPath.CStr(), Error);
        if (!Error)
        {
            std::filesystem::remove(VertexOutput, Error);
        }
        return false;
    }

    return true;
}

bool FShaderCompiler::LoadProgramBinary(
    const FString& VertexPath,
    const FString& FragmentPath,
    FShaderProgramBinary& OutBinary)
{
    FShaderProgramBinary Loaded;
    if (!ReadBGFXShaderBinary(VertexPath, EShaderStage::Vertex, Loaded.VertexShader)
        || !ReadBGFXShaderBinary(FragmentPath, EShaderStage::Fragment, Loaded.FragmentShader))
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Could not load a valid BGFX vertex/fragment shader binary pair.");
        return false;
    }

    OutBinary = eastl::move(Loaded);
    return true;
}
