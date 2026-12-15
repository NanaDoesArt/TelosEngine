#include "BGFX/BGFXShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <regex>
#include <set>
#include <system_error>
#include <tuple>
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

    bool GetBGFXAttribute(
        const FRHIShaderVarying& Varying,
        bgfx::Attrib::Enum& OutAttribute,
        std::string& OutName)
    {
        std::string Semantic(Varying.Semantic.CStr());
        std::transform(Semantic.begin(), Semantic.end(), Semantic.begin(),
            [](unsigned char Ch) { return static_cast<char>(std::toupper(Ch)); });
        if (Semantic == "POSITION" && Varying.SemanticIndex == 0)
        {
            OutAttribute = bgfx::Attrib::Position; OutName = "a_position"; return true;
        }
        if (Semantic == "NORMAL" && Varying.SemanticIndex == 0)
        {
            OutAttribute = bgfx::Attrib::Normal; OutName = "a_normal"; return true;
        }
        if (Semantic == "TANGENT" && Varying.SemanticIndex == 0)
        {
            OutAttribute = bgfx::Attrib::Tangent; OutName = "a_tangent"; return true;
        }
        if (Semantic == "BITANGENT" && Varying.SemanticIndex == 0)
        {
            OutAttribute = bgfx::Attrib::Bitangent; OutName = "a_bitangent"; return true;
        }
        if (Semantic == "COLOR" && Varying.SemanticIndex < 4)
        {
            OutAttribute = static_cast<bgfx::Attrib::Enum>(bgfx::Attrib::Color0 + Varying.SemanticIndex);
            OutName = "a_color" + std::to_string(Varying.SemanticIndex); return true;
        }
        if (Semantic == "TEXCOORD" && Varying.SemanticIndex < 8)
        {
            OutAttribute = static_cast<bgfx::Attrib::Enum>(bgfx::Attrib::TexCoord0 + Varying.SemanticIndex);
            OutName = "a_texcoord" + std::to_string(Varying.SemanticIndex); return true;
        }
        if (Semantic == "BLENDINDICES" && Varying.SemanticIndex == 0)
        {
            OutAttribute = bgfx::Attrib::Indices; OutName = "a_indices"; return true;
        }
        if (Semantic == "BLENDWEIGHT" && Varying.SemanticIndex == 0)
        {
            OutAttribute = bgfx::Attrib::Weight; OutName = "a_weight"; return true;
        }
        return false;
    }

    bool GetBGFXType(const FRHIShaderVarying& Varying, std::string& OutType)
    {
        if (Varying.ComponentCount < 1 || Varying.ComponentCount > 4)
            return false;
        const char* Prefix = nullptr;
        const char* ScalarName = nullptr;
        switch (Varying.ScalarType)
        {
        case ERHIShaderScalarType::Float: Prefix = "vec"; ScalarName = "float"; break;
        case ERHIShaderScalarType::Int: Prefix = "ivec"; ScalarName = "int"; break;
        case ERHIShaderScalarType::UInt: Prefix = "uvec"; ScalarName = "uint"; break;
        case ERHIShaderScalarType::Bool: Prefix = "bvec"; ScalarName = "bool"; break;
        default: return false;
        }
        if (Varying.ComponentCount == 1)
        {
            OutType = ScalarName;
        }
        else
        {
            OutType = std::string(Prefix) + std::to_string(Varying.ComponentCount);
        }
        return true;
    }

    std::string GetBGFXSemantic(const FRHIShaderVarying& Varying)
    {
        std::string Semantic(Varying.Semantic.CStr());
        std::transform(Semantic.begin(), Semantic.end(), Semantic.begin(),
            [](unsigned char Ch) { return static_cast<char>(std::toupper(Ch)); });
        if (Semantic == "COLOR" || Semantic == "TEXCOORD" || Varying.SemanticIndex != 0)
            Semantic += std::to_string(Varying.SemanticIndex);
        return Semantic;
    }

    std::string GetBGFXVaryingName(const FRHIShaderVarying& Varying)
    {
        std::string Name = "v_";
        for (const char* Ch = Varying.Semantic.CStr(); *Ch; ++Ch)
        {
            const unsigned char Value = static_cast<unsigned char>(*Ch);
            Name.push_back(std::isalnum(Value) ? static_cast<char>(std::tolower(Value)) : '_');
        }
        Name += std::to_string(Varying.SemanticIndex);
        return Name;
    }

    bool RewriteGLSLInterfaceVariable(
        std::string& ShaderText,
        const FRHIShaderVarying& Varying,
        const char* Qualifier,
        const std::string& TargetName,
        uint32_t TargetLocation)
    {
        const std::regex DeclarationPattern(
            "(layout\\s*\\(\\s*location\\s*=\\s*)" + std::to_string(Varying.Location)
            + "(\\s*\\)\\s*" + Qualifier + "\\s+)"
            + "([A-Za-z_][A-Za-z0-9_]*\\s+)([A-Za-z_][A-Za-z0-9_]*)(\\s*(?:\\[[^\\]]+\\])?\\s*;)");
        std::smatch Match;
        if (!std::regex_search(ShaderText, Match, DeclarationPattern))
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/BGFX] Could not match reflected {} location {} in GLSL.",
                Qualifier, Varying.Location);
            return false;
        }
        const std::string OriginalName = Match.str(4);
        const size_t Start = static_cast<size_t>(Match.position(0));
        const std::string Replacement = Match.str(1) + std::to_string(TargetLocation)
            + Match.str(2) + Match.str(3) + TargetName + Match.str(5);
        ShaderText.replace(Start, Match.length(0), Replacement);

        if (OriginalName != TargetName)
        {
            const std::regex IdentifierPattern("\\b" + OriginalName + "\\b");
            ShaderText = std::regex_replace(ShaderText, IdentifierPattern, TargetName);
        }
        return true;
    }

    bool NormalizeGLSL(
        const std::filesystem::path& Source,
        const std::filesystem::path& Output,
        const std::filesystem::path& VaryingDefinition,
        const FRHIShaderCompileDesc& Desc)
    {
        std::ifstream Input(Source, std::ios::binary);
        if (!Input) return false;
        std::ostringstream Contents;
        Contents << Input.rdbuf();
        if (Input.bad()) return false;

        std::istringstream Lines(Contents.str());
        std::ostringstream Normalized;
        std::string Line;
        while (std::getline(Lines, Line))
        {
            const size_t First = Line.find_first_not_of(" \\t");

            // BGFX shaderc owns the target GLSL version and injects its own
            // #version directive after processing the $input / $output directives.
            // Keeping Slang's #version here would place it after BGFX-generated
            // preprocessor directives, where GLSL requires it to be the first directive.
            if (First != std::string::npos && Line.compare(First, 8, "#version") == 0)
            {
                continue;
            }

            // Slang emits these GLSL default-layout declarations for matrix packing.
            // BGFX shaderc's GLSL frontend does not accept the standalone uniform /
            // buffer layout statements, even in raw mode. BGFX owns the backend's
            // uniform packing convention, so keep the shader declarations themselves
            // and omit only these frontend-incompatible defaults.
            static const std::regex MatrixLayoutPattern(
                R"(^\s*layout\s*\(\s*(row_major|column_major)\s*\)\s*(uniform|buffer)\s*;\s*$)");
            if (std::regex_match(Line, MatrixLayoutPattern))
                continue;

            Normalized << Line << '\n';
        }
        std::string ShaderText = Normalized.str();

        std::ostringstream VaryingText;
        std::set<std::string> Inputs;
        std::set<std::string> Outputs;
        auto AddVarying = [&](const FRHIShaderVarying& Varying, const std::string& Name)
        {
            if (Varying.Semantic.IsEmpty()) return false;
            std::string Type;
            if (!GetBGFXType(Varying, Type)) return false;
            const std::string Semantic = GetBGFXSemantic(Varying);
            VaryingText << Type << ' ' << Name << " : " << Semantic << ";\n";
            return true;
        };

        if (Desc.Stage == ERHIShaderStage::Vertex)
        {
            for (const FRHIShaderVarying& Varying : Desc.Interface.Inputs)
            {
                if (Varying.bSystemValue) continue;
                bgfx::Attrib::Enum Attribute;
                std::string Name;
                if (!GetBGFXAttribute(Varying, Attribute, Name) || !AddVarying(Varying, Name)
                    || !RewriteGLSLInterfaceVariable(
                        ShaderText, Varying, "in", Name, static_cast<uint32_t>(Attribute)))
                    return false;
                Inputs.insert(Name);
            }

            for (const FRHIShaderVarying& Varying : Desc.Interface.Outputs)
            {
                if (Varying.bSystemValue) continue;
                const std::string Name = GetBGFXVaryingName(Varying);
                if (!AddVarying(Varying, Name)
                    || !RewriteGLSLInterfaceVariable(ShaderText, Varying, "out", Name, Varying.Location))
                    return false;
                Outputs.insert(Name);
            }
        }
        else if (Desc.Stage == ERHIShaderStage::Fragment)
        {
            for (const FRHIShaderVarying& Varying : Desc.Interface.Inputs)
            {
                if (Varying.bSystemValue) continue;
                const std::string Name = GetBGFXVaryingName(Varying);
                if (!AddVarying(Varying, Name)
                    || !RewriteGLSLInterfaceVariable(ShaderText, Varying, "in", Name, Varying.Location))
                    return false;
                Inputs.insert(Name);
            }
        }

        std::ofstream VaryingFile(VaryingDefinition, std::ios::binary | std::ios::trunc);
        if (!VaryingFile) return false;
        const std::string VaryingContents = VaryingText.str();
        if (VaryingContents.empty())
        {
            VaryingFile.put('\n');
        }
        else
        {
            VaryingFile.write(VaryingContents.data(), static_cast<std::streamsize>(VaryingContents.size()));
        }
        if (!VaryingFile.good()) return false;

        std::ostringstream Directives;
        auto WriteDirective = [&](const char* Token, const std::set<std::string>& Names)
        {
            if (Names.empty()) return;
            Directives << '$' << Token << ' ';
            bool bFirst = true;
            for (const std::string& Name : Names)
            {
                if (!bFirst) Directives << ", ";
                Directives << Name;
                bFirst = false;
            }
            Directives << '\n';
        };
        WriteDirective("input", Inputs);
        WriteDirective("output", Outputs);

        std::ofstream Out(Output, std::ios::binary | std::ios::trunc);
        if (!Out) return false;
        const std::string DirectivesText = Directives.str();
        Out.write(DirectivesText.data(), static_cast<std::streamsize>(DirectivesText.size()));
        Out.write(ShaderText.data(), static_cast<std::streamsize>(ShaderText.size()));
        return Out.good();
    }


    bool NormalizeHLSL(
        const std::filesystem::path& Source,
        const std::filesystem::path& Output,
        const std::filesystem::path& VaryingDefinition,
        const FRHIShaderCompileDesc& Desc)
    {
        // HLSL carries its interface semantics in the generated source. BGFX still
        // needs its canonical attribute/varying declarations and interface hashes.
        std::ifstream Input(Source, std::ios::binary);
        if (!Input) return false;
        std::ostringstream Contents;
        Contents << Input.rdbuf();
        if (Input.bad()) return false;

        std::ostringstream VaryingText;
        std::set<std::string> Inputs;
        std::set<std::string> Outputs;
        auto AddVarying = [&](const FRHIShaderVarying& Varying, const std::string& Name)
        {
            if (Varying.Semantic.IsEmpty()) return false;
            std::string Type;
            if (!GetBGFXType(Varying, Type)) return false;
            VaryingText << Type << ' ' << Name << " : "
                << GetBGFXSemantic(Varying) << ";\\n";
            return true;
        };

        if (Desc.Stage == ERHIShaderStage::Vertex)
        {
            for (const FRHIShaderVarying& Varying : Desc.Interface.Inputs)
            {
                if (Varying.bSystemValue) continue;
                bgfx::Attrib::Enum Attribute;
                std::string Name;
                if (!GetBGFXAttribute(Varying, Attribute, Name) || !AddVarying(Varying, Name))
                    return false;
                Inputs.insert(Name);
            }
            for (const FRHIShaderVarying& Varying : Desc.Interface.Outputs)
            {
                if (Varying.bSystemValue) continue;
                const std::string Name = GetBGFXVaryingName(Varying);
                if (!AddVarying(Varying, Name)) return false;
                Outputs.insert(Name);
            }
        }
        else if (Desc.Stage == ERHIShaderStage::Fragment)
        {
            for (const FRHIShaderVarying& Varying : Desc.Interface.Inputs)
            {
                if (Varying.bSystemValue) continue;
                const std::string Name = GetBGFXVaryingName(Varying);
                if (!AddVarying(Varying, Name)) return false;
                Inputs.insert(Name);
            }
        }

        std::ofstream VaryingFile(VaryingDefinition, std::ios::binary | std::ios::trunc);
        if (!VaryingFile) return false;
        const std::string VaryingContents = VaryingText.str();
        if (VaryingContents.empty()) VaryingFile.put('\\n');
        else VaryingFile.write(VaryingContents.data(),
            static_cast<std::streamsize>(VaryingContents.size()));
        if (!VaryingFile.good()) return false;

        std::ostringstream Directives;
        auto WriteDirective = [&](const char* Token, const std::set<std::string>& Names)
        {
            if (Names.empty()) return;
            Directives << '    {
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

    const bool bGLSL = Desc.SourceLanguage == ERHIShaderSourceLanguage::GLSL;
    const bool bHLSL = Desc.SourceLanguage == ERHIShaderSourceLanguage::HLSL;
    if (!bGLSL && !bHLSL)
    {
        fs::remove_all(TempDirectory, Error);
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] This renderer requires GLSL or HLSL Slang output.");
        return false;
    }

    const fs::path ShaderPath = TempDirectory / (bGLSL ? "shader.glsl" : "shader.hlsl");
    const fs::path VaryingDefinitionPath = TempDirectory / "varying.def.sc";
    const fs::path BinaryPath = TempDirectory / "shader.bin";
    const bool bPrepared = bGLSL
        ? NormalizeGLSL(SourcePath, ShaderPath, VaryingDefinitionPath, Desc)
        : NormalizeHLSL(SourcePath, ShaderPath, VaryingDefinitionPath, Desc);
    if (!bPrepared)
    {
        fs::remove_all(TempDirectory, Error);
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Failed to prepare {} input for shaderc.",
            bGLSL ? "GLSL" : "HLSL");
        return false;
    }

    TArray<FString> Arguments;
    Arguments.Add("--raw");
    Arguments.Add("--varyingdef");
    Arguments.Add(FString(VaryingDefinitionPath.string().c_str()));
    Arguments.Add("-f");
    Arguments.Add(FString(ShaderPath.string().c_str()));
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
 << Token << ' ';
            bool bFirst = true;
            for (const std::string& Name : Names)
            {
                if (!bFirst) Directives << ", ";
                Directives << Name;
                bFirst = false;
            }
            Directives << '\\n';
        };
        WriteDirective("input", Inputs);
        WriteDirective("output", Outputs);

        std::ofstream Out(Output, std::ios::binary | std::ios::trunc);
        if (!Out) return false;
        const std::string DirectivesText = Directives.str();
        const std::string ShaderText = Contents.str();
        Out.write(DirectivesText.data(), static_cast<std::streamsize>(DirectivesText.size()));
        Out.write(ShaderText.data(), static_cast<std::streamsize>(ShaderText.size()));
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
    const fs::path VaryingDefinitionPath = TempDirectory / "varying.def.sc";
    const fs::path BinaryPath = TempDirectory / "shader.bin";
    if (!NormalizeGLSL(SourcePath, GLSLPath, VaryingDefinitionPath, Desc))
    {
        fs::remove_all(TempDirectory, Error);
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Failed to prepare GLSL input for shaderc.");
        return false;
    }

    TArray<FString> Arguments;
    Arguments.Add("--raw");
    Arguments.Add("--varyingdef");
    Arguments.Add(FString(VaryingDefinitionPath.string().c_str()));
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
