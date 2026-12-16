#pragma once

#include "RenderCoreAPI.h"
#include "Containers/Array.h"
#include "Math/IntRect.h"
#include "RenderCore/RenderTargetResource.h"

class FRenderTargetResource;
class FRenderPass;
class IShaderProgramFactory;

// ==============================================================================
// Renderer composition.
//
// A renderer owns an ordered list of non-owning layers. Surface, scene, and game
// are layers rather than special cases, so the same compositor can stack them
// without knowing which module produced each one.
//
// The context exposes renderer abstractions only. It never exposes an RHI device,
// a backend pass, or a game-thread render-target interface.
// ==============================================================================
class RenderCore_API IRenderLayer
{
public:
    virtual ~IRenderLayer() = default;

    virtual const char* GetLayerName() const = 0;

    // Lower values render first. Scene layers normally sit below Surface/UI.
    virtual int32_t GetSortOrder() const = 0;

    virtual void Render(struct FRenderContext& Context) = 0;
};

struct FRenderContext
{
    FRenderTargetResource& Target;
    FIntRect ViewportRect;
    FRenderPass& Pass;
    float DeltaSeconds = 0.0f;

    // Borrowed from Engine for the duration of this render call. Render layers
    // request programs through the RenderCore contract without owning the provider.
    IShaderProgramFactory* ShaderPrograms = nullptr;
};

class RenderCore_API FRenderer
{
public:
    void AddLayer(IRenderLayer* Layer);
    bool RemoveLayer(IRenderLayer* Layer);
    void RemoveAllLayers();

    bool ContainsLayer(const IRenderLayer* Layer) const;
    int32_t GetNumLayers() const { return Layers.Num(); }

    void Render(FRenderContext& Context);

private:
    // Kept sorted by GetSortOrder(); equal-order layers retain insertion order.
    TArray<IRenderLayer*> Layers;
};
