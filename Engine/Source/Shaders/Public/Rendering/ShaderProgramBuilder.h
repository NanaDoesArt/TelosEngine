#pragma once

#include "ShadersAPI.h"
#include "Rendering/ShaderCompiler.h"
#include "RenderCore/GPUResources.h"

// Engine-owned bridge from project shader source to a RenderCore GPU program.
// Compilation details stay inside Engine::Shaders; RenderCore and Scene consume
// only the resulting backend-neutral resource wrapper.
class Shaders_API FShaderProgramBuilder
{
public:
    // Compiles both stages, asks the active RHI backend to generate its shader binaries, then creates
    // the RenderCore resource on the supplied device. OutProgram is replaced only
    // after a complete program has been created successfully.
    static bool CompileAndCreate(
        IRHIDevice& Device,
        const FShaderProgramCompileDesc& Desc,
        FShaderProgram& OutProgram);
};
