#pragma once

#include <SurfaceRendererAPI.h>

#include "SurfaceCore.h"
#include "Templates/SmartPointer.h"

class FRenderDevice;
class IShaderProgramFactory;

// Creates the active RenderCore-backed implementation of the SurfaceCore renderer contract.
// Must be called and destroyed on the Engine Render Thread because the implementation owns GPU resources.
SurfaceRenderer_API TUniquePtr<ISurfaceRenderer> CreateSurfaceRenderer(
    FRenderDevice& Device,
    IShaderProgramFactory& ShaderPrograms);
