#include "Rendering/ShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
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

    std::filesystem::path ResolveBuildTool(
        const FString& OverridePath,
        const char* ToolFileName)
    {
        namespace fs = std::filesystem;
        if (!OverridePath.IsEmpty())
        {
            return fs::path(OverridePath.CStr());
        }

        const char* PlatformDirectory = GetHostToolDirectory();
        if (!PlatformDirectory)
        {
            return {};
        }

        // Search upward from both the running executable and the working
        // directory. This supports source-tree launches and packaged builds
        // without making the project developer provide tool paths.
        std::vector<fs::path> SearchRoots;
        const FString ExecutablePath = FPlatformProcess::GetExecutablePath();
        if (!ExecutablePath.IsEmpty())
        {
            SearchRoots.emplace_back(fs::path(ExecutablePath.CStr()).parent_path());
        }
        const FString WorkingDirectory = FPlatformProcess::GetWorkingDirectory();
        if (!WorkingDirectory.IsEmpty())
        {
            SearchRoots.emplace_back(WorkingDirectory.CStr());
        }

        for (const fs::path& Root : SearchRoots)
        {
            fs::path CandidateRoot = Root;
            for (int32_t Depth = 0; Depth < 8 && !CandidateRoot.empty(); ++Depth)
            {
                const fs::path Candidate =
                    CandidateRoot / "BuildTools" / PlatformDirectory / ToolFileName;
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

    bool ResolveCompilerPaths(
        const FShaderCompileDesc& Desc,
        std::filesystem::path& OutSlangCompiler,
        std::filesystem::path& OutBGFXCompiler)
    {
        OutSlangCompiler = ResolveBuildTool(Desc.SlangCompilerPath,
#if defined(_WIN32)
            "slangc.exe");
#else
            "slangc");
#endif
        OutBGFXCompiler = ResolveBuildTool(Desc.BGFXShaderCompilerPath,
#if defined(_WIN32)
            "shaderc.exe");
#else
            "shaderc");
#endif
        if (OutSlangCompiler.empty() || OutBGFXCompiler.empty())
        {
            TELOS_LOG(LogCore, Error,
                "[ShaderCompiler] Could not locate the host Slang and BGFX shaderc tools. "
                "Expected them in BuildTools/<platform>/ or provide explicit tool overrides.");
            return false;
        }
        return true;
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

    bool NormalizeGLSLForBGFX(const std::filesystem::path& Path)
    {
        std::ifstream Input(Path, std::ios::binary);
        if (!Input)
        {
            return false;
        }

        std::ostringstream Source;
        Source << Input.rdbuf();
        if (Input.bad())
        {
            return false;
        }

        std::istringstream Lines(Source.str());
        std::ostringstream Normalized;
        std::string Line;
        while (std::getline(Lines, Line))
        {
            const size_t First = Line.find_first_not_of(" \t");
            if (First != std::string::npos
                && Line.compare(First, 8, "#version") == 0)
            {
                continue;
            }
            Normalized << Line << '\n';
        }

        std::ofstream Output(Path, std::ios::binary | std::ios::trunc);
        if (!Output)
        {
            return false;
        }
        const std::string Text = Normalized.str();
        Output.write(Text.data(), static_cast<std::streamsize>(Text.size()));
        return Output.good();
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
    fs::path ReflectionPath = Desc.ReflectionOutputPath.IsEmpty()
        ? fs::path(OutputPath.string() + ".reflection.json")
        : fs::absolute(fs::path(Desc.ReflectionOutputPath.CStr()), Error);
    if (Error || ReflectionPath == OutputPath || ReflectionPath == IntermediatePath
        || ReflectionPath == SourcePath)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Invalid reflection output path for '{}'.", Desc.SourcePath.CStr());
        return false;
    }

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
    Error.clear();
    if (!ReflectionPath.parent_path().empty())
    {
        fs::create_directories(ReflectionPath.parent_path(), Error);
        if (Error)
        {
            TELOS_LOG(LogCore, Error,
                "[ShaderCompiler] Could not create reflection output directory '{}'.",
                ReflectionPath.parent_path().string().c_str());
            return false;
        }
    }

    // Remove stale outputs first so a failed compiler invocation can never leave
    // a previous successful binary looking like the result of this compilation.
    fs::remove(OutputPath, Error);
    Error.clear();
    fs::remove(IntermediatePath, Error);
    Error.clear();
    fs::remove(ReflectionPath, Error);
    Error.clear();

    fs::path SlangCompilerPath;
    fs::path BGFXCompilerPath;
    if (!ResolveCompilerPaths(Desc, SlangCompilerPath, BGFXCompilerPath))
    {
        return false;
    }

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
    SlangArguments.Add("-reflection-json");
    SlangArguments.Add(FString(ReflectionPath.string().c_str()));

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
        FString(SlangCompilerPath.string().c_str()),
        SlangArguments,
        Desc.WorkingDirectory,
        "Slang"))
    {
        if (!Desc.bKeepIntermediate)
        {
            fs::remove(IntermediatePath, Error);
        }
        fs::remove(ReflectionPath, Error);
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
        fs::remove(ReflectionPath, Error);
        return false;
    }

    if (!NormalizeGLSLForBGFX(IntermediatePath))
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Could not normalize Slang GLSL output for BGFX shaderc.");
        if (!Desc.bKeepIntermediate)
        {
            fs::remove(IntermediatePath, Error);
        }
        fs::remove(ReflectionPath, Error);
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
    if (!Desc.BGFXVaryingDefinitionPath.IsEmpty())
    {
        BGFXArguments.Add("--varyingdef");
        BGFXArguments.Add(Desc.BGFXVaryingDefinitionPath);
    }
    BGFXArguments.Add("-o");
    BGFXArguments.Add(FString(OutputPath.string().c_str()));

    const bool bPackaged = RunCompiler(
        FString(BGFXCompilerPath.string().c_str()),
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
        fs::remove(ReflectionPath, Error);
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
        fs::remove(ReflectionPath, Error);
        return false;
    }

    Error.clear();
    if (!fs::is_regular_file(ReflectionPath, Error) || Error
        || fs::file_size(ReflectionPath, Error) == 0 || Error)
    {
        TELOS_LOG(LogCore, Error,
            "[ShaderCompiler] Slang did not produce reflection metadata for '{}'.",
            Desc.SourcePath.CStr());
        fs::remove(OutputPath, Error);
        fs::remove(ReflectionPath, Error);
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
        || VertexDesc.BGFXVaryingDefinitionPath != FragmentDesc.BGFXVaryingDefinitionPath
        || VertexDesc.OutputPath == FragmentDesc.OutputPath
        || (!VertexDesc.ReflectionOutputPath.IsEmpty()
            && VertexDesc.ReflectionOutputPath == FragmentDesc.ReflectionOutputPath))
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
        std::filesystem::path VertexReflection = VertexDesc.ReflectionOutputPath.IsEmpty()
            ? std::filesystem::path(VertexDesc.OutputPath.CStr() + std::string(".reflection.json"))
            : std::filesystem::path(VertexDesc.ReflectionOutputPath.CStr());
        VertexReflection = std::filesystem::absolute(VertexReflection, Error);
        std::filesystem::remove(VertexReflection, Error);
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
