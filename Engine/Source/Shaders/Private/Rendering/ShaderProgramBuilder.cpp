#include "Rendering/ShaderProgramBuilder.h"

#include <limits>
#include <filesystem>
#include <system_error>

bool FShaderProgramBuilder::CompileAndCreate(
    IRHIDevice& Device,
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    if (!Desc.VertexShader.IsValid()
        || !Desc.FragmentShader.IsValid()
        || Desc.VertexShader.Stage != EShaderStage::Vertex
        || Desc.FragmentShader.Stage != EShaderStage::Fragment
        || Desc.VertexShader.OutputPath == Desc.FragmentShader.OutputPath)
    {
        return false;
    }

    if (!FShaderCompiler::CompileProgramToBGFXBinaries(
        Desc.VertexShader, Desc.FragmentShader))
    {
        return false;
    }

    FShaderProgramBinary Binary;
    if (!FShaderCompiler::LoadProgramBinary(
        Desc.VertexShader.OutputPath,
        Desc.FragmentShader.OutputPath,
        Binary))
    {
        return false;
    }

    if (Binary.VertexShader.IsEmpty()
        || Binary.FragmentShader.IsEmpty()
        || static_cast<uint64_t>(Binary.VertexShader.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())
        || static_cast<uint64_t>(Binary.FragmentShader.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
    {
        return false;
    }

    FRHIShaderProgramDesc RHIDesc;
    RHIDesc.VertexShaderData = Binary.VertexShader.GetData();
    RHIDesc.VertexShaderSize = static_cast<uint32_t>(Binary.VertexShader.Num());
    RHIDesc.FragmentShaderData = Binary.FragmentShader.GetData();
    RHIDesc.FragmentShaderSize = static_cast<uint32_t>(Binary.FragmentShader.Num());
    RHIDesc.DebugName = Desc.DebugName.IsEmpty() ? nullptr : Desc.DebugName.CStr();

    FShaderProgram CreatedProgram;
    if (!CreatedProgram.Create(Device, RHIDesc))
    {
        return false;
    }

    OutProgram = eastl::move(CreatedProgram);
    return true;
}
