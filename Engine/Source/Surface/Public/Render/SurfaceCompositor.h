#pragma once

#include "SurfaceAPI.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"

class FRenderTargetResource;

// Per-window context exposed to Surface-owned composition layers.
struct FSurfaceRenderContext
{
    FRenderTargetResource& Target;
    float DeltaSeconds = 0.0f;
    FIntPoint LogicalSize;
};

class Surface_API ISurfaceRenderLayer
{
public:
    virtual ~ISurfaceRenderLayer() = default;
    virtual const char* GetLayerName() const = 0;
    virtual int32_t GetSortOrder() const = 0;
    virtual void Render(FSurfaceRenderContext& Context) = 0;
};

// Surface owns composition order. RenderCore supplies the GPU resources and pass
// primitives, but does not own or schedule application-facing layers.
class Surface_API FSurfaceCompositor
{
public:
    void AddLayer(ISurfaceRenderLayer* Layer);
    bool RemoveLayer(ISurfaceRenderLayer* Layer);
    void RemoveAllLayers();
    bool ContainsLayer(const ISurfaceRenderLayer* Layer) const;
    int32_t GetNumLayers() const { return Layers.Num(); }
    void Render(FSurfaceRenderContext& Context);

private:
    TArray<ISurfaceRenderLayer*> Layers;
};
