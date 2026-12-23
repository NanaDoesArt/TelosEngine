#include "Shaders.h"

#include "RenderCore/ShaderProgramFactory.h"
#include "Rendering/ShaderProgramBuilder.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <atomic>
#include <string>

namespace
{
    bool MaterializeShaderSource(
        const FString& SourcePath,
        const FString& SourceText,
        const FString& GeneratedPath,
        FString& OutPath)
    {
        if (!SourcePath.IsEmpty())
        {
            OutPath = SourcePath;
            return true;
        }

        if (SourceText.IsEmpty())
            return false;

        const std::string Text(SourceText.CStr(), static_cast<std::size_t>(SourceText.Len()));
        TArray<uint8_t> Bytes;
        Bytes.SetNum(static_cast<int32_t>(Text.size()));
        if (!Text.empty())
            std::copy(Text.begin(), Text.end(), reinterpret_cast<char*>(Bytes.GetData()));
        if (!FFileSystem::WriteFileAtomically(GeneratedPath, Bytes))
            return false;

        OutPath = GeneratedPath;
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
                    TELOS_LOG(LogCore, Error,
                        "[Shaders] E_SHADER_PROGRAM_SOURCE_INVALID: '{}': compute programs require source and a compute entry point.",
                        Desc.DebugName.CStr());
                    return false;
                }
            }
            else if ((Desc.VertexSourcePath.IsEmpty() && Desc.VertexSource.IsEmpty())
                || (Desc.FragmentSourcePath.IsEmpty() && Desc.FragmentSource.IsEmpty())
                || Desc.VertexEntryPoint.IsEmpty()
                || Desc.FragmentEntryPoint.IsEmpty())
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_PROGRAM_SOURCE_INVALID: '{}': graphics programs require vertex and pixel source plus both entry-point names.",
                    Desc.DebugName.CStr());
                return false;
            }

            static std::atomic<uint64_t> NextBuildId{0};

            FString TemporaryRoot;
            if (!FFileSystem::GetTemporaryDirectory(TemporaryRoot))
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_TEMPORARY_DIRECTORY_FAILED: '{}' could not resolve a temporary shader build directory.",
                    Desc.DebugName.CStr());
                return false;
            }

            const FString OutputDirectory = FPaths::Combine(
                FPaths::Combine(
                    FPaths::Combine(TemporaryRoot, FString("TelosEngine")),
                    FString("Shaders")),
                FString(("Program_" + std::to_string(NextBuildId.fetch_add(1))).c_str()));

            if (!FFileSystem::CreateDirectoryTree(OutputDirectory))
                return false;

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
                        FPaths::Combine(OutputDirectory, FString("Compute.slang")),
                        CompileDesc.ComputeShader.SourcePath))
                {
                    FFileSystem::RemoveDirectoryTree(OutputDirectory);
                    return false;
                }

                CompileDesc.ComputeShader.EntryPoint = Desc.ComputeEntryPoint;
                CompileDesc.ComputeShader.Stage = EShaderStage::Compute;
                CompileDesc.ComputeShader.OutputPath =
                    FPaths::Combine(OutputDirectory, FString("Compute.shaderbin"));
                ApplyCompileSettings(CompileDesc.ComputeShader);
            }
            else
            {
                if (!MaterializeShaderSource(
                        Desc.VertexSourcePath,
                        Desc.VertexSource,
                        FPaths::Combine(OutputDirectory, FString("Vertex.slang")),
                        CompileDesc.VertexShader.SourcePath)
                    || !MaterializeShaderSource(
                        Desc.FragmentSourcePath,
                        Desc.FragmentSource,
                        FPaths::Combine(OutputDirectory, FString("Fragment.slang")),
                        CompileDesc.FragmentShader.SourcePath))
                {
                    FFileSystem::RemoveDirectoryTree(OutputDirectory);
                    return false;
                }

                CompileDesc.VertexShader.EntryPoint = Desc.VertexEntryPoint;
                CompileDesc.VertexShader.Stage = EShaderStage::Vertex;
                CompileDesc.VertexShader.OutputPath =
                    FPaths::Combine(OutputDirectory, FString("Vertex.shaderbin"));
                CompileDesc.VertexShader.WorkingDirectory = Desc.WorkingDirectory;
                CompileDesc.VertexShader.IncludeDirectories = Desc.IncludeDirectories;
                CompileDesc.VertexShader.Definitions = Desc.Definitions;
                CompileDesc.VertexShader.bKeepIntermediate = Desc.bKeepIntermediate;

                CompileDesc.FragmentShader.EntryPoint = Desc.FragmentEntryPoint;
                CompileDesc.FragmentShader.Stage = EShaderStage::Fragment;
                CompileDesc.FragmentShader.OutputPath =
                    FPaths::Combine(OutputDirectory, FString("Fragment.shaderbin"));
                CompileDesc.FragmentShader.WorkingDirectory = Desc.WorkingDirectory;
                CompileDesc.FragmentShader.IncludeDirectories = Desc.IncludeDirectories;
                CompileDesc.FragmentShader.Definitions = Desc.Definitions;
                CompileDesc.FragmentShader.bKeepIntermediate = Desc.bKeepIntermediate;
            }

            const bool bCreated =
                FShaderProgramBuilder::CompileAndCreate(Device, CompileDesc, OutProgram);

            if (!Desc.bKeepIntermediate)
            {
                FFileSystem::RemoveDirectoryTree(OutputDirectory);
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
