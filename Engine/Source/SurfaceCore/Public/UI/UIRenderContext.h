#pragma once

#include "Math/IntPoint.h"
#include "Math/IntRect.h"

class FRenderPass;

// Passed by Surface while an RDG graphics pass is recording. SurfaceCore
// renders into this pass and never acquires or presents a window target.
struct FUIRenderContext
{
    FRenderPass& Pass;
    FIntPoint LogicalSize;
    FIntRect PhysicalRect;
};
