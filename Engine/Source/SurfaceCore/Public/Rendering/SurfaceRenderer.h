#pragma once

#include "SurfaceCoreAPI.h"
#include "Rendering/SurfaceDrawList.h"

struct FSurfaceRendererContext
{
    // Opaque command context owned by Surface's active composition pass.
    // Only the selected renderer implementation may interpret this pointer.
    void* NativeCommandContext = nullptr;
    FIntPoint LogicalSize;
    FIntRect PhysicalRect;
};

class SurfaceCore_API ISurfaceRenderer
{
public:
    virtual ~ISurfaceRenderer() = default;

    virtual bool IsInitialized() const = 0;
    virtual bool Render(
        const FSurfaceDrawList& DrawList,
        const FSurfaceRendererContext& Context) = 0;

    // Releases resources collected after documents or contexts were destroyed.
    // This operation has no render-pass dependency but must run on the renderer thread.
    virtual bool ReleaseResources(const FSurfaceDrawList& ReleasedResources) = 0;
};
