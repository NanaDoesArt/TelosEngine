#include "Rendering/ShaderProgramBuilder.h"

#include <limits>
#include <filesystem>
#include <system_error>

namespace
{
    ERHIShaderStage ToRHIStage(EShaderStage Stage)
    {
        switch (Stage)
        {
        case EShaderStage::Vertex: return ERHIShaderStage::Vertex;
        case EShaderStage::Fragment: return ERHIShaderStage::Fragment;
        case EShaderStage::Compute: return ERHIShaderStage::Compute;
        default: return ERHIShaderStage::Vertex;
        }
    }

    struct FIntermediateShaderCleanup
    {
        const FShaderCompileDesc& Vertex;
        const FShaderCompileDesc& Fragment;

        ~FIntermediateShaderCleanup()
        {
            std::error_code Error;
            if (!Vertex.bKeepIntermediate && !Vertex.OutputPath.IsEmpty())
            {
                std::filesystem::remove(Vertex.OutputPath.CStr(), Error);
            }
            Error.clear();
            if (!Fragment.bKeepIntermediate && !Fragment.OutputPath.IsEmpty())
            {
                std::filesystem::remove(Fragment.OutputPath.CStr(), Error);
            }
        }
    };
}

bool FShaderProgramBuilder::CompileAndCreate(
    IRHIDevice& Device,
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    if (!Desc.VertexShader.IsValid()
        || !Desc.FragmentShader.IsValid()
        || EffectiveDesc.VertexShader.Stage != EShaderStage::Vertex
        || EffectiveDesc.FragmentShader.Stage != EShaderStage::Fragment
        || EffectiveDesc.VertexShader.OutputPath == EffectiveDesc.FragmentShader.OutputPath)
    {
        return false;
    }

    const FRHIShaderCompilerOptions CompilerOptions = Device.GetShaderCompilerOptions();
    if (!CompilerOptions.IsValid())
    {
        return false;
    }

    const char* SlangTarget = nullptr;
    switch (CompilerOptions.SourceLanguage)
    {
    case ERHIShaderSourceLanguage::GLSL: SlangTarget = "glsl"; break;
    case ERHIShaderSourceLanguage::SPIRV: SlangTarget = "spirv"; break;
    default: return false;
    }

    FShaderProgramCompileDesc EffectiveDesc = Desc;
    EffectiveDesc.VertexShader.IntermediateTarget = SlangTarget;
    EffectiveDesc.FragmentShader.IntermediateTarget = SlangTarget;
    EffectiveDesc.VertexShader.IntermediateProfile = CompilerOptions.Profile;
    EffectiveDesc.FragmentShader.IntermediateProfile = CompilerOptions.Profile;

    FIntermediateShaderCleanup Cleanup{EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader};
    if (!FShaderCompiler::CompileProgramToIntermediate(
        EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader))
    {
        return false;
    }

    FRHIShaderCompileDesc VertexCompileDesc;
    VertexCompileDesc.SourcePath = Desc.VertexShader.OutputPath;
    VertexCompileDesc.WorkingDirectory = EffectiveDesc.VertexShader.WorkingDirectory;
    VertexCompileDesc.Stage = ToRHIStage(Desc.VertexShader.Stage);
    VertexCompileDesc.SourceLanguage = CompilerOptions.SourceLanguage;

    FRHIShaderCompileDesc FragmentCompileDesc;
    FragmentCompileDesc.SourcePath = Desc.FragmentShader.OutputPath;
    FragmentCompileDesc.WorkingDirectory = EffectiveDesc.FragmentShader.WorkingDirectory;
    FragmentCompileDesc.Stage = ToRHIStage(Desc.FragmentShader.Stage);
    FragmentCompileDesc.SourceLanguage = CompilerOptions.SourceLanguage;

    TArray<uint8_t> VertexBinary;
    TArray<uint8_t> FragmentBinary;
    if (!Device.CompileShader(VertexCompileDesc, VertexBinary)
        || !Device.CompileShader(FragmentCompileDesc, FragmentBinary))
    {
        return false;
    }

    if (VertexBinary.IsEmpty()
        || FragmentBinary.IsEmpty()
        || static_cast<uint64_t>(VertexBinary.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())
        || static_cast<uint64_t>(FragmentBinary.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
    {
        return false;
    }

    FRHIShaderProgramDesc RHIDesc;
    RHIDesc.VertexShaderData = VertexBinary.GetData();
    RHIDesc.VertexShaderSize = static_cast<uint32_t>(VertexBinary.Num());
    RHIDesc.FragmentShaderData = FragmentBinary.GetData();
    RHIDesc.FragmentShaderSize = static_cast<uint32_t>(FragmentBinary.Num());
    RHIDesc.DebugName = EffectiveDesc.DebugName.IsEmpty() ? nullptr : EffectiveDesc.DebugName.CStr();

    FShaderProgram CreatedProgram;
    if (!CreatedProgram.Create(Device, RHIDesc))
    {
        return false;
    }

    OutProgram = eastl::move(CreatedProgram);
    return true;
}
