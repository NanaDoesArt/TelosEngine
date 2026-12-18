#include "Shaders.h"

#include "RenderCore/ShaderProgramFactory.h"
#include "Rendering/ShaderProgramBuilder.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace
{
    bool MaterializeShaderSource(
        const FString& SourcePath,
        const FString& SourceText,
        const std::filesystem::path& GeneratedPath,
        FString& OutPath)
    {
        if (!SourcePath.IsEmpty())
        {
            OutPath = SourcePath;
            return true;
        }

        if (SourceText.IsEmpty())
        {
            return false;
        }

        std::ofstream File(GeneratedPath, std::ios::binary | std::ios::trunc);
        if (!File)
        {
            return false;
        }

        const char* Text = SourceText.CStr();
        File.write(Text, static_cast<std::streamsize>(std::strlen(Text)));
        if (!File.good())
        {
            return false;
        }

        OutPath = FString(GeneratedPath.string().c_str());
        return true;
    }

    class FSlangShaderProgramFactory final : public IShaderProgramFactory
    {
    public:
        bool CreateProgram(
            FRenderDevice& Device,
            const FShaderProgramSourceDesc& Desc,
            FShaderProgram& OutProgram) override
        {
            const bool bCompute = Desc.IsCompute();
            if (bCompute)
            {
                if ((Desc.ComputeSourcePath.IsEmpty() && Desc.ComputeSource.IsEmpty())
                    || Desc.ComputeEntryPoint.IsEmpty())
                {
                    return false;
                }
            }
            else if ((Desc.VertexSourcePath.IsEmpty() && Desc.VertexSource.IsEmpty())
                || (Desc.FragmentSourcePath.IsEmpty() && Desc.FragmentSource.IsEmpty())
                || Desc.VertexEntryPoint.IsEmpty()
                || Desc.FragmentEntryPoint.IsEmpty())
            {
                return false;
            }

            static std::atomic<uint64_t> NextBuildId{0};

            std::error_code Error;
            const std::filesystem::path TemporaryRoot =
                std::filesystem::temp_directory_path(Error);
            if (Error)
            {
                return false;
            }

            const std::filesystem::path OutputDirectory =
                TemporaryRoot
                / "TelosEngine"
                / "Shaders"
                / ("Program_" + std::to_string(NextBuildId.fetch_add(1)));

            std::filesystem::create_directories(OutputDirectory, Error);
            if (Error)
            {
                return false;
            }

            FShaderProgramCompileDesc CompileDesc;
            CompileDesc.DebugName = Desc.DebugName;

            if (bCompute)
            {
                auto ApplyCompileSettings = [&](FShaderCompileDesc& CompileShader)
                {
                    CompileShader.WorkingDirectory = Desc.WorkingDirectory;
                    CompileShader.IncludeDirectories = Desc.IncludeDirectories;
                    CompileShader.Definitions = Desc.Definitions;
                    CompileShader.bKeepIntermediate = Desc.bKeepIntermediate;
                };

                if (!MaterializeShaderSource(
                        Desc.ComputeSourcePath,
                        Desc.ComputeSource,
                        OutputDirectory / "Compute.slang",
                        CompileDesc.ComputeShader.SourcePath))
                {
                    std::filesystem::remove_all(OutputDirectory, Error);
                    return false;
                }

                CompileDesc.ComputeShader.EntryPoint = Desc.ComputeEntryPoint;
                CompileDesc.ComputeShader.Stage = EShaderStage::Compute;
                CompileDesc.ComputeShader.OutputPath =
                    FString((OutputDirectory / "Compute.glsl").string().c_str());
                ApplyCompileSettings(CompileDesc.ComputeShader);
            }
            else
            {
                if (!MaterializeShaderSource(
                        Desc.VertexSourcePath,
                        Desc.VertexSource,
                        OutputDirectory / "Vertex.slang",
                        CompileDesc.VertexShader.SourcePath)
                    || !MaterializeShaderSource(
                        Desc.FragmentSourcePath,
                        Desc.FragmentSource,
                        OutputDirectory / "Fragment.slang",
                        CompileDesc.FragmentShader.SourcePath))
                {
                    std::filesystem::remove_all(OutputDirectory, Error);
                    return false;
                }

                CompileDesc.VertexShader.EntryPoint = Desc.VertexEntryPoint;
                CompileDesc.VertexShader.Stage = EShaderStage::Vertex;
                CompileDesc.VertexShader.OutputPath =
                    FString((OutputDirectory / "Vertex.glsl").string().c_str());
                CompileDesc.VertexShader.WorkingDirectory = Desc.WorkingDirectory;
                CompileDesc.VertexShader.IncludeDirectories = Desc.IncludeDirectories;
                CompileDesc.VertexShader.Definitions = Desc.Definitions;
                CompileDesc.VertexShader.bKeepIntermediate = Desc.bKeepIntermediate;

                CompileDesc.FragmentShader.EntryPoint = Desc.FragmentEntryPoint;
                CompileDesc.FragmentShader.Stage = EShaderStage::Fragment;
                CompileDesc.FragmentShader.OutputPath =
                    FString((OutputDirectory / "Fragment.glsl").string().c_str());
                CompileDesc.FragmentShader.WorkingDirectory = Desc.WorkingDirectory;
                CompileDesc.FragmentShader.IncludeDirectories = Desc.IncludeDirectories;
                CompileDesc.FragmentShader.Definitions = Desc.Definitions;
                CompileDesc.FragmentShader.bKeepIntermediate = Desc.bKeepIntermediate;
            }

            const bool bCreated =
                FShaderProgramBuilder::CompileAndCreate(Device, CompileDesc, OutProgram);

            if (!Desc.bKeepIntermediate)
            {
                Error.clear();
                std::filesystem::remove_all(OutputDirectory, Error);
            }

            return bCreated;
        }
    };

    FSlangShaderProgramFactory GShaderProgramFactory;
}

IShaderProgramFactory& GetShaderProgramFactory()
{
    return GShaderProgramFactory;
}
