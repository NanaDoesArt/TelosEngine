#pragma once

#include <SurfaceRendererAPI.h>

#include "SurfaceCore.h"
#include "Templates/SmartPointer.h"

class FRenderDevice;
class IShaderProgramFactory;

// Creates the active RenderCore-backed implementation of the SurfaceCore renderer contract.
SurfaceRenderer_API TUniquePtr<ISurfaceRenderer> CreateSurfaceRenderer(
    FRenderDevice& Device,
    IShaderProgramFactory& ShaderPrograms);
