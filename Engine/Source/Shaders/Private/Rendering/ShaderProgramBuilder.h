#pragma once

#include "Rendering/ShaderCompiler.h"
#include "RenderCore/GPUResources.h"

// Internal bridge from source compilation to a backend-neutral RenderCore program.
// Consumers use IShaderProgramFactory from RenderCore instead of this class.
class FShaderProgramBuilder
{
public:
    static bool CompileAndCreate(
        IRHIDevice& Device,
        const FShaderProgramCompileDesc& Desc,
        FShaderProgram& OutProgram);
    static bool CompileAndCreate(
        IRHIDevice& Device,
        const FShaderComputeProgramCompileDesc& Desc,
        FShaderProgram& OutProgram);
};
