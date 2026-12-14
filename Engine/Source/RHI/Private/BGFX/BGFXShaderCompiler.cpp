#include "BGFX/BGFXShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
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

    const char* GetBGFXPlatform()
    {
#if defined(_WIN32)
        return "windows";
#elif defined(__APPLE__)
#if defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
        return "ios";
#else
        return "osx";
#endif
#elif defined(__ANDROID__)
        return "android";
#elif defined(__linux__)
        return "linux";
#else
        return nullptr;
#endif
    }

    bool GetBGFXProfile(bgfx::RendererType::Enum Renderer, const char*& OutProfile)
    {
        switch (Renderer)
        {
        case bgfx::RendererType::Direct3D11: OutProfile = "s_5_0"; return true;
        case bgfx::RendererType::Direct3D12: OutProfile = "s_6_0"; return true;
        case bgfx::RendererType::Metal: OutProfile = "metal"; return true;
        case bgfx::RendererType::Vulkan: OutProfile = "spirv"; return true;
        case bgfx::RendererType::OpenGL: OutProfile = "430"; return true;
        case bgfx::RendererType::OpenGLES: OutProfile = "300_es"; return true;
        default: return false;
        }
    }

    std::filesystem::path ResolveShaderCompiler()
    {
        namespace fs = std::filesystem;
        const char* HostDirectory = GetHostToolDirectory();
        if (!HostDirectory)
        {
            return {};
        }
#if defined(_WIN32)
        constexpr const char* ToolName = "shaderc.exe";
#else
        constexpr const char* ToolName = "shaderc";
#endif
        std::vector<fs::path> Roots;
        const FString Executable = FPlatformProcess::GetExecutablePath();
        if (!Executable.IsEmpty())
        {
            Roots.emplace_back(fs::path(Executable.CStr()).parent_path());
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
                const fs::path Candidate = CandidateRoot / "BuildTools" / HostDirectory / ToolName;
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

    bool NormalizeGLSL(const std::filesystem::path& Source, const std::filesystem::path& Output)
    {
        std::ifstream Input(Source, std::ios::binary);
        if (!Input)
        {
            return false;
        }
        std::ostringstream Contents;
        Contents << Input.rdbuf();
        if (Input.bad())
        {
            return false;
        }
        std::istringstream Lines(Contents.str());
        std::ostringstream Normalized;
        std::string Line;
        while (std::getline(Lines, Line))
        {
            const size_t First = Line.find_first_not_of(" \t");
            if (First != std::string::npos && Line.compare(First, 8, "#version") == 0)
            {
                continue;
            }
            Normalized << Line << '\n';
        }
        std::ofstream Out(Output, std::ios::binary | std::ios::trunc);
        if (!Out)
        {
            return false;
        }
        const std::string Text = Normalized.str();
        Out.write(Text.data(), static_cast<std::streamsize>(Text.size()));
        return Out.good();
    }

    const char* GetStageName(ERHIShaderStage Stage)
    {
        switch (Stage)
        {
        case ERHIShaderStage::Vertex: return "vertex";
        case ERHIShaderStage::Fragment: return "fragment";
        case ERHIShaderStage::Compute: return "compute";
        default: return nullptr;
        }
    }

    char GetStagePrefix(ERHIShaderStage Stage)
    {
        switch (Stage)
        {
        case ERHIShaderStage::Vertex: return 'V';
        case ERHIShaderStage::Fragment: return 'F';
        case ERHIShaderStage::Compute: return 'C';
        default: return '\0';
        }
    }

    std::atomic<uint64_t> NextTemporaryId{0};
}

bool CompileBGFXShader(
    const FRHIShaderCompileDesc& Desc,
    bgfx::RendererType::Enum Renderer,
    TArray<uint8_t>& OutBinary)
{
    namespace fs = std::filesystem;
    const char* Stage = GetStageName(Desc.Stage);
    const char* Platform = GetBGFXPlatform();
    const char* Profile = nullptr;
    if (Desc.SourceLanguage != ERHIShaderSourceLanguage::GLSL
        || !Stage || !Platform || !GetBGFXProfile(Renderer, Profile))
    {
        TELOS_LOG(LogCore, Error,
            "[RHI/BGFX] The active renderer or shader source format has no supported shaderc target.");
        return false;
    }

    std::error_code Error;
    const fs::path SourcePath = fs::absolute(Desc.SourcePath.CStr(), Error);
    if (Error || !fs::is_regular_file(SourcePath, Error) || Error)
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Intermediate shader source does not exist.");
        return false;
    }

    const fs::path Compiler = ResolveShaderCompiler();
    if (Compiler.empty())
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Could not locate BuildTools/<platform>/shaderc.");
        return false;
    }

    const uint64_t Id = NextTemporaryId.fetch_add(1, std::memory_order_relaxed);
    const auto Stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path TempDirectory = fs::temp_directory_path()
        / ("TelosEngine-BGFX-" + std::to_string(Stamp) + "-" + std::to_string(Id));
    fs::create_directories(TempDirectory, Error);
    if (Error)
    {
        return false;
    }

    const fs::path GLSLPath = TempDirectory / "shader.glsl";
    const fs::path BinaryPath = TempDirectory / "shader.bin";
    if (!NormalizeGLSL(SourcePath, GLSLPath))
    {
        fs::remove_all(TempDirectory, Error);
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Failed to prepare GLSL input for shaderc.");
        return false;
    }

    TArray<FString> Arguments;
    Arguments.Add("--raw");
    Arguments.Add("-f");
    Arguments.Add(FString(GLSLPath.string().c_str()));
    Arguments.Add("--type");
    Arguments.Add(Stage);
    Arguments.Add("--platform");
    Arguments.Add(Platform);
    Arguments.Add("-p");
    Arguments.Add(Profile);
    Arguments.Add("-o");
    Arguments.Add(FString(BinaryPath.string().c_str()));

    int32_t ReturnCode = -1;
    const bool bStarted = FPlatformProcess::ExecProcess(
        FString(Compiler.string().c_str()), Arguments, Desc.WorkingDirectory, ReturnCode);
    bool bSuccess = bStarted && ReturnCode == 0;

    if (bSuccess)
    {
        std::ifstream Stream(BinaryPath, std::ios::binary | std::ios::ate);
        std::streamoff Size = 0;
        if (Stream)
        {
            Size = static_cast<std::streamoff>(Stream.tellg());
        }
        if (!Stream || Size <= 4 || static_cast<uint64_t>(Size) > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        {
            bSuccess = false;
        }
        else
        {
            Stream.seekg(0, std::ios::beg);
            std::vector<uint8_t> Bytes(static_cast<size_t>(Size));
            if (!Stream.read(reinterpret_cast<char*>(Bytes.data()), static_cast<std::streamsize>(Size))
                || Bytes[0] != static_cast<uint8_t>(GetStagePrefix(Desc.Stage))
                || Bytes[1] != 'S' || Bytes[2] != 'H')
            {
                bSuccess = false;
            }
            else
            {
                OutBinary.Empty(static_cast<int32_t>(Bytes.size()));
                for (uint8_t Byte : Bytes)
                {
                    OutBinary.Add(Byte);
                }
            }
        }
    }

    fs::remove_all(TempDirectory, Error);
    if (!bSuccess)
    {
        OutBinary.Empty();
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] shaderc failed to produce a valid shader binary.");
    }
    return bSuccess;
}
