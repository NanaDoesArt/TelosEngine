#pragma once

#include "Rendering/ShaderCompiler.h"
#include "RenderCore/GPUResources.h"

// Internal bridge from source compilation to a backend-neutral RenderCore program.
// Consumers use IShaderProgramFactory from RenderCore instead of this class.
class FShaderProgramBuilder
{
public:
    static bool CompileAndCreate(
        FRenderDevice& Device,
        const FShaderProgramCompileDesc& Desc,
        FShaderProgram& OutProgram);
    static bool CompileAndCreate(
        FRenderDevice& Device,
        const FShaderComputeProgramCompileDesc& Desc,
        FShaderProgram& OutProgram);

    // Creates a program from cooked binary/reflection sidecars without invoking Slang.
    static bool CreateFromCooked(
        FRenderDevice& Device,
        const FShaderProgramCompileDesc& Desc,
        FShaderProgram& OutProgram);
};
