#pragma once

#include "ShadersAPI.h"
#include "Rendering/ShaderCompiler.h"

class IShaderProgramFactory;

// Returns the shader-program provider owned by the Shaders module.
// Required consumers obtain it through this module API; presentation modules
// receive the provider from Engine rather than performing module/service discovery.
Shaders_API IShaderProgramFactory& GetShaderProgramFactory();
