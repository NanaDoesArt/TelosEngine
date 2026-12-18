#include "BGFX/BGFXShaderCompiler.h"

#include "Core.h"
#include "HAL/PlatformProcess.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstring>
#include <cstdlib>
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
            // BGFX consumes the leading $input / $output directives before passing
            // the remaining source to the OpenGL driver. Preserve Slang's #version
            // as the first GLSL directive; raw mode does not inject one itself.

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

    bool FlattenSlangParameterGroupBuffers(std::string& ShaderText)
    {
        // Slang lowers parameter groups to a struct followed by a cbuffer
        // containing one instance. Flatten that wrapper for BGFX's glslang
        // frontend while preserving the cbuffer declaration and register.
        const std::string StructPrefix = "struct ";
        size_t SearchPosition = 0;
        while ((SearchPosition = ShaderText.find(StructPrefix, SearchPosition)) != std::string::npos)
        {
            const size_t NameStart = SearchPosition + std::strlen("struct ");
            const size_t NameEnd = ShaderText.find_first_of(" \t\r\n{", NameStart);
            if (NameEnd == std::string::npos) break;
            const std::string StructName = ShaderText.substr(NameStart, NameEnd - NameStart);

            const size_t StructOpen = ShaderText.find('{', NameEnd);
            const size_t StructClose = StructOpen == std::string::npos
                ? std::string::npos : ShaderText.find("};", StructOpen);
            if (StructClose == std::string::npos)
            {
                SearchPosition = NameEnd;
                continue;
            }
            const std::string Members = ShaderText.substr(StructOpen + 1, StructClose - StructOpen - 1);

            const size_t CBufferStart = ShaderText.find("cbuffer ", StructClose + 2);
            if (CBufferStart == std::string::npos) break;
            const size_t CBufferOpen = ShaderText.find('{', CBufferStart);
            const size_t CBufferClose = CBufferOpen == std::string::npos
                ? std::string::npos : ShaderText.find('}', CBufferOpen);
            if (CBufferClose == std::string::npos)
            {
                SearchPosition = StructClose + 2;
                continue;
            }

            const std::string Header = ShaderText.substr(CBufferStart, CBufferOpen - CBufferStart);
            const std::string Body = ShaderText.substr(CBufferOpen + 1, CBufferClose - CBufferOpen - 1);
            const size_t First = Body.find_first_not_of(" \t\r\n");
            const size_t Last = Body.find_last_not_of(" \t\r\n");
            if (First == std::string::npos)
            {
                SearchPosition = CBufferClose + 1;
                continue;
            }
            const std::string Declaration = Body.substr(First, Last - First + 1);
            const std::string ExpectedPrefix = StructName + " ";
            if (Declaration.compare(0, ExpectedPrefix.size(), ExpectedPrefix) != 0
                || Declaration.back() != ';')
            {
                SearchPosition = CBufferClose + 1;
                continue;
            }

            const std::string InstanceName = Declaration.substr(
                ExpectedPrefix.size(), Declaration.size() - ExpectedPrefix.size() - 1);
            if (InstanceName.empty()
                || InstanceName.find_first_of(" \t\r\n") != std::string::npos)
            {
                SearchPosition = CBufferClose + 1;
                continue;
            }

            // BGFX's SPIR-V frontend only accepts application uniforms in
            // its stage-specific block named "UniformBlock". Any other HLSL
            // cbuffer is reflected as an unsupported implicit $Global uniform.
            const size_t CBufferKeywordStart = Header.find("cbuffer ");
            if (CBufferKeywordStart == std::string::npos)
            {
                SearchPosition = CBufferClose + 1;
                continue;
            }
            const size_t CBufferKeywordEnd = CBufferKeywordStart + std::strlen("cbuffer ");
            const size_t CBufferNameEnd = Header.find_first_of(" \t\r\n:", CBufferKeywordEnd);
            if (CBufferNameEnd == std::string::npos)
            {
                SearchPosition = CBufferClose + 1;
                continue;
            }
            const std::string Flattened = Header.substr(0, CBufferKeywordEnd)
                + "UniformBlock" + Header.substr(CBufferNameEnd)
                + "{\n" + Members + "\n}";
            ShaderText.replace(CBufferStart, CBufferClose + 1 - CBufferStart, Flattened);
            ShaderText.erase(SearchPosition, StructClose + 2 - SearchPosition);

            const std::regex MemberAccess(
                "\\b" + InstanceName + "[ \\t]*\\.[ \\t]*([A-Za-z_][A-Za-z0-9_]*)");
            ShaderText = std::regex_replace(ShaderText, MemberAccess, "$1");
            SearchPosition = CBufferStart;
        }
        return true;
    }

    std::string TrimCopy(const std::string& Value)
    {
        const size_t First = Value.find_first_not_of(" \t\r\n");
        if (First == std::string::npos) return {};
        const size_t Last = Value.find_last_not_of(" \t\r\n");
        return Value.substr(First, Last - First + 1);
    }

    const FRHIShaderVarying* FindReflectedInput(
        const FRHIShaderStageInterface& Interface,
        const std::string& SemanticToken)
    {
        for (const FRHIShaderVarying& Varying : Interface.Inputs)
        {
            std::string Semantic = Varying.Semantic.CStr();
            std::transform(Semantic.begin(), Semantic.end(), Semantic.begin(),
                [](unsigned char Ch) { return static_cast<char>(std::toupper(Ch)); });
            if (SemanticToken == Semantic)
                return &Varying;
            if (SemanticToken == Semantic + std::to_string(Varying.SemanticIndex))
                return &Varying;
        }
        return nullptr;
    }

    // Slang emits HLSL entry points with a single struct parameter (for example
    // `VertexOutput main(VertexInput input)`). Glslang reflects those inputs as
    // `input.Member`, which BGFX cannot match to its canonical `a_*` attribute
    // names. Flatten the generated input struct into standalone parameters named
    // by BGFX so shaderc records the correct attribute ids in the shader binary.
    bool NormalizeHLSLVertexInputs(
        std::string& ShaderText,
        const FRHIShaderCompileDesc& Desc)
    {
        if (Desc.Stage != ERHIShaderStage::Vertex)
            return true;

        const std::regex MainPattern("\\bmain\\s*\\(");
        std::smatch MainMatch;
        if (!std::regex_search(ShaderText, MainMatch, MainPattern))
            return false;

        const size_t OpenParen = static_cast<size_t>(MainMatch.position(0) + MainMatch.length(0) - 1);
        int32_t Depth = 0;
        size_t CloseParen = std::string::npos;
        for (size_t Index = OpenParen; Index < ShaderText.size(); ++Index)
        {
            if (ShaderText[Index] == '(') ++Depth;
            else if (ShaderText[Index] == ')')
            {
                if (--Depth == 0)
                {
                    CloseParen = Index;
                    break;
                }
            }
        }
        if (CloseParen == std::string::npos)
            return false;

        size_t NextToken = CloseParen + 1;
        while (NextToken < ShaderText.size()
            && std::isspace(static_cast<unsigned char>(ShaderText[NextToken])))
            ++NextToken;
        if (NextToken >= ShaderText.size() || ShaderText[NextToken] != '{')
            return false;

        const std::string ParameterList = TrimCopy(
            ShaderText.substr(OpenParen + 1, CloseParen - OpenParen - 1));
        if (ParameterList.empty())
            return true;

        std::smatch ParameterMatch;
        static const std::regex StructParameterPattern(
            "^([A-Za-z_][A-Za-z0-9_]*)\\s+([A-Za-z_][A-Za-z0-9_]*)$");
        if (!std::regex_match(ParameterList, ParameterMatch, StructParameterPattern))
            return true;

        const std::string StructType = ParameterMatch.str(1);
        const std::string ParameterName = ParameterMatch.str(2);

        std::smatch StructMatch;
        const std::regex StructPattern(
            "\\bstruct\\s+" + StructType + "\\s*\\{");
        if (!std::regex_search(ShaderText, StructMatch, StructPattern))
            return false;
        const size_t StructBodyStart = static_cast<size_t>(
            StructMatch.position(0) + StructMatch.length(0));
        const size_t StructBodyEnd = ShaderText.find('}', StructBodyStart);
        if (StructBodyEnd == std::string::npos)
            return false;

        const std::string StructBody = ShaderText.substr(
            StructBodyStart, StructBodyEnd - StructBodyStart);
        std::vector<std::string> FlattenedParameters;
        struct FMemberRename { std::string From; std::string To; };
        std::vector<FMemberRename> Renames;

        std::istringstream Stream(StructBody);
        std::string Declaration;
        while (std::getline(Stream, Declaration, ';'))
        {
            Declaration = TrimCopy(Declaration);
            if (Declaration.empty())
                continue;

            const size_t Comment = Declaration.find("//");
            if (Comment != std::string::npos)
                Declaration = TrimCopy(Declaration.substr(0, Comment));
            if (Declaration.empty())
                continue;

            const size_t Colon = Declaration.find(':');
            if (Colon == std::string::npos)
                return false;

            const std::string Left = TrimCopy(Declaration.substr(0, Colon));
            const std::string SemanticToken = TrimCopy(Declaration.substr(Colon + 1));
            std::smatch MemberMatch;
            static const std::regex MemberPattern(
                "^(.+?)\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*(\\[[^\\]]*\\])?$");
            if (!std::regex_match(Left, MemberMatch, MemberPattern) || SemanticToken.empty())
                return false;

            const std::string Type = TrimCopy(MemberMatch.str(1));
            const std::string MemberName = MemberMatch.str(2);
            const std::string ArraySuffix = MemberMatch.str(3);

            std::string UpperSemantic = SemanticToken;
            std::transform(UpperSemantic.begin(), UpperSemantic.end(), UpperSemantic.begin(),
                [](unsigned char Ch) { return static_cast<char>(std::toupper(Ch)); });

            const FRHIShaderVarying* Reflected = FindReflectedInput(
                Desc.Interface, UpperSemantic);
            if (!Reflected)
            {
                TELOS_LOG(LogCore, Error,
                    "[RHI/BGFX] Vertex input semantic '{}' was not present in Slang reflection.",
                    SemanticToken.c_str());
                return false;
            }

            std::string TargetName = MemberName;
            if (!Reflected->bSystemValue)
            {
                bgfx::Attrib::Enum Attribute;
                if (!GetBGFXAttribute(*Reflected, Attribute, TargetName))
                {
                    TELOS_LOG(LogCore, Error,
                        "[RHI/BGFX] Unsupported vertex input semantic '{}'.",
                        SemanticToken.c_str());
                    return false;
                }
            }

            Renames.push_back({ MemberName, TargetName });
            FlattenedParameters.push_back(
                Type + " " + TargetName + ArraySuffix + " : " + SemanticToken);
        }

        if (FlattenedParameters.empty())
            return false;

        for (const FMemberRename& Rename : Renames)
        {
            const std::regex ReferencePattern(
                "\\b" + ParameterName + "\\s*\\.\\s*" + Rename.From + "\\b");
            ShaderText = std::regex_replace(ShaderText, ReferencePattern, Rename.To);
        }

        std::string Replacement;
        for (size_t Index = 0; Index < FlattenedParameters.size(); ++Index)
        {
            if (Index != 0) Replacement += ", ";
            Replacement += FlattenedParameters[Index];
        }
        ShaderText.replace(OpenParen + 1, CloseParen - OpenParen - 1, Replacement);
        return true;
    }

    // D3D12 links vertex outputs and pixel inputs by signature register
    // index. Slang's fragment output does not mention SV_Position, so the
    // first user varying would be assigned v0 even though the vertex shader
    // emits SV_Position in o0 first. Declare the matching system-value input
    // up front so the register assignments line up for PSO creation.
    bool EnsureHLSLFragmentPositionInput(std::string& ShaderText)
    {
        const std::regex MainPattern("\\bmain\\s*\\(");
        std::smatch MainMatch;
        if (!std::regex_search(ShaderText, MainMatch, MainPattern))
            return false;

        const size_t OpenParen = static_cast<size_t>(
            MainMatch.position(0) + MainMatch.length(0) - 1);
        int32_t Depth = 0;
        size_t CloseParen = std::string::npos;
        for (size_t Index = OpenParen; Index < ShaderText.size(); ++Index)
        {
            if (ShaderText[Index] == '(') ++Depth;
            else if (ShaderText[Index] == ')')
            {
                if (--Depth == 0)
                {
                    CloseParen = Index;
                    break;
                }
            }
        }
        if (CloseParen == std::string::npos)
            return false;

        const std::string ParameterList = TrimCopy(
            ShaderText.substr(OpenParen + 1, CloseParen - OpenParen - 1));
        static const std::regex PositionSemanticPattern(
            ":\\s*SV_Position\\b", std::regex::icase);
        if (std::regex_search(ParameterList, PositionSemanticPattern))
            return true;

        static const char* const PositionDeclaration =
            "float4 _telos_sv_position : SV_Position";
        if (ParameterList.empty())
        {
            ShaderText.insert(OpenParen + 1, PositionDeclaration);
            return true;
        }

        std::smatch ParameterMatch;
        static const std::regex StructParameterPattern(
            "^(?:in\\s+)?([A-Za-z_][A-Za-z0-9_]*)\\s+([A-Za-z_][A-Za-z0-9_]*)$");
        if (std::regex_match(ParameterList, ParameterMatch, StructParameterPattern))
        {
            const std::string StructType = ParameterMatch.str(1);
            const std::regex StructPattern(
                "\\bstruct\\s+" + StructType + "\\s*\\{");
            std::smatch StructMatch;
            if (!std::regex_search(ShaderText, StructMatch, StructPattern))
                return false;
            const size_t BodyStart = static_cast<size_t>(
                StructMatch.position(0) + StructMatch.length(0));
            const size_t BodyEnd = ShaderText.find('}', BodyStart);
            if (BodyEnd == std::string::npos)
                return false;
            const std::string Body = ShaderText.substr(BodyStart, BodyEnd - BodyStart);
            if (std::regex_search(Body, PositionSemanticPattern))
                return true;
            if (Body.find("_telos_sv_position") != std::string::npos)
                return false;
            ShaderText.insert(BodyStart,
                "\n    float4 _telos_sv_position : SV_Position;");
            return true;
        }

        ShaderText.insert(OpenParen + 1,
            std::string(PositionDeclaration) + ", ");
        return true;
    }

    bool NormalizeHLSL(
        const std::filesystem::path& Source,
        const std::filesystem::path& Output,
        const std::filesystem::path& VaryingDefinition,
        const FRHIShaderCompileDesc& Desc)
    {
        // HLSL carries interface semantics in the generated source. BGFX still
        // needs canonical declarations and interface hashes from the reflection.
        std::ifstream Input(Source, std::ios::binary);
        if (!Input) return false;
        std::ostringstream Contents;
        Contents << Input.rdbuf();
        if (Input.bad() || Desc.EntryPoint.IsEmpty()) return false;

        // BGFX's Vulkan SPIR-V frontend fixes the HLSL entry point to "main".
        // Slang preserves the entry-point name supplied by the shader asset,
        // so rename that symbol in the emitted HLSL before handing it to BGFX.
        const std::string EntryPoint = Desc.EntryPoint.CStr();
        const std::regex EntryPointPattern(
            "\\b" + EntryPoint + "\\b");
        std::string ShaderText = std::regex_replace(Contents.str(), EntryPointPattern, "main");
        if (!NormalizeHLSLVertexInputs(ShaderText, Desc)) return false;
        if (Desc.Stage == ERHIShaderStage::Fragment
            && !EnsureHLSLFragmentPositionInput(ShaderText)) return false;
        if (!FlattenSlangParameterGroupBuffers(ShaderText)) return false;

        std::ostringstream VaryingText;
        std::set<std::string> Inputs;
        std::set<std::string> Outputs;
        auto AddVarying = [&](const FRHIShaderVarying& Varying, const std::string& Name)
        {
            if (Varying.Semantic.IsEmpty()) return false;
            std::string Type;
            if (!GetBGFXType(Varying, Type)) return false;
            VaryingText << Type << ' ' << Name << " : "
                << GetBGFXSemantic(Varying) << ";\n";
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
        if (VaryingContents.empty()) VaryingFile.put('\n');
        else VaryingFile.write(VaryingContents.data(),
            static_cast<std::streamsize>(VaryingContents.size()));
        if (!VaryingFile.good()) return false;

        // Keep the backend translation visible while validating the vertex-input
        // contract. These diagnostics are emitted once per stage and stay entirely
        // inside the BGFX RHI implementation; shader assets never need BGFX syntax.
        static std::atomic<bool> bLoggedVertexInput{false};
        static std::atomic<bool> bLoggedFragmentInput{false};
        std::atomic<bool>& bLogged = Desc.Stage == ERHIShaderStage::Vertex
            ? bLoggedVertexInput : bLoggedFragmentInput;
        bool bExpected = false;
        if (bLogged.compare_exchange_strong(bExpected, true, std::memory_order_relaxed))
        {
            TELOS_LOG(LogCore, Info,
                "[RHI/BGFX] Normalized HLSL for {} stage:\\n{}",
                (Desc.Stage == ERHIShaderStage::Vertex ? "vertex" : "fragment"), ShaderText.c_str());
            TELOS_LOG(LogCore, Info,
                "[RHI/BGFX] Generated varying definition for {} stage:\\n{}",
                (Desc.Stage == ERHIShaderStage::Vertex ? "vertex" : "fragment"), VaryingText.str().c_str());
        }

        std::ostringstream Directives;
        auto WriteDirective = [&](const char* Token, const std::set<std::string>& Names)
        {
            if (Names.empty()) return;
            Directives << static_cast<char>(36) << Token << ' ';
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
    if ((Desc.SourceLanguage != ERHIShaderSourceLanguage::GLSL
            && Desc.SourceLanguage != ERHIShaderSourceLanguage::HLSL)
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
    const fs::path ShaderPath = TempDirectory / (bGLSL ? "shader.glsl" : "shader.hlsl");
    const fs::path VaryingDefinitionPath = TempDirectory / "varying.def.sc";
    const fs::path BinaryPath = TempDirectory / "shader.bin";
    const bool bPrepared = bGLSL
        ? NormalizeGLSL(SourcePath, ShaderPath, VaryingDefinitionPath, Desc)
        : NormalizeHLSL(SourcePath, ShaderPath, VaryingDefinitionPath, Desc);
    if (!bPrepared)
    {
        TELOS_LOG(LogCore, Error,
            "[RHI/BGFX] Failed to prepare {} input for shaderc. Diagnostic files retained at '{}'.",
            bGLSL ? "GLSL" : "HLSL", TempDirectory.string().c_str());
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

    const char* KeepIntermediates = std::getenv("TELOS_KEEP_SHADER_INTERMEDIATES");
    const bool bKeepIntermediates = KeepIntermediates && std::strcmp(KeepIntermediates, "1") == 0;
    if (bSuccess && !bKeepIntermediates)
    {
        fs::remove_all(TempDirectory, Error);
    }
    else if (!bSuccess)
    {
        OutBinary.Empty();
        TELOS_LOG(LogCore, Error,
            "[RHI/BGFX] shaderc failed to produce a valid shader binary. Diagnostic files retained at '{}'.",
            TempDirectory.string().c_str());
    }
    else
    {
        TELOS_LOG(LogCore, Info,
            "[RHI/BGFX] Shader intermediates retained at '{}'.",
            TempDirectory.string().c_str());
    }
    return bSuccess;
}
