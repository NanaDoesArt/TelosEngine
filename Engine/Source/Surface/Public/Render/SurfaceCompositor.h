#pragma once

#include "SurfaceAPI.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Math/Color.h"
#include "Content/SurfaceCoordinateSpace.h"
#include "RenderCore/RenderGraphResources.h"

class FRenderTargetResource;

// Per-window context exposed to Surface-owned composition layers.
struct FSurfaceRenderContext
{
    FRenderTargetResource& Target;
    float DeltaSeconds = 0.0f;
    FSurfaceCoordinateSpace CoordinateSpace;
    FLinearColor BackgroundColor{ 0.055f, 0.065f, 0.085f, 1.0f };
    bool bIsFinalLayer = false;
};

class Surface_API ISurfaceRenderLayer
{
public:
    virtual ~ISurfaceRenderLayer() = default;
    virtual const char* GetLayerName() const = 0;
    virtual int32_t GetSortOrder() const = 0;
    virtual void Render(FSurfaceRenderContext& Context) = 0;
    virtual bool AddToRenderGraph(
        FRDGBuilder& Graph,
        FSurfaceRenderContext& Context,
        FRDGTextureRef Output,
        bool bFinalLayer,
        bool bClearBeforeDraw) = 0;

    // True only when this layer overwrites every target pixel without blending.
    // The compositor uses only its first layer to decide whether a background
    // clear is unnecessary.
    virtual bool CoversSurfaceOpaque(const FSurfaceRenderContext&) const { return false; }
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
    bool HasOpaqueFullscreenBase(const FSurfaceRenderContext& Context) const;
    int32_t GetNumLayers() const { return Layers.Num(); }
    void Render(FSurfaceRenderContext& Context);

private:
    bool HasOpaqueFullscreenBase(
        const FSurfaceRenderContext& Context,
        const TArray<ISurfaceRenderLayer*>& LayerSnapshot) const;

    TArray<ISurfaceRenderLayer*> Layers;
    bool bRendering = false;
    FRDGBuilder RenderGraph;
};
