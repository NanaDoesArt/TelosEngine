#pragma once

#include "RHI/Types.h"

#include <bgfx/bgfx.h>

bool CompileBGFXShader(
    const FRHIShaderCompileDesc& Desc,
    bgfx::RendererType::Enum Renderer,
    TArray<uint8_t>& OutBinary);
