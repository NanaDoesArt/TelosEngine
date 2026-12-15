#pragma once

#include "RendererAPI.h"
#include "Containers/Array.h"
#include "Renderer/SceneView.h"

class FRenderTargetResource;
class FScene;

// A group of views rendered as one scene submission. The scene and target are
// non-owning; the world and viewport own their respective lifetimes.
struct Renderer_API FSceneViewFamily
{
    explicit FSceneViewFamily(
        FScene& InScene,
        FRenderTargetResource& InRenderTarget,
        float InDeltaSeconds = 0.0f)
        : Scene(&InScene)
        , RenderTarget(&InRenderTarget)
        , DeltaSeconds(InDeltaSeconds)
    {
    }

    void AddView(const FSceneView& View)
    {
        if (View.IsValid())
        {
            Views.Add(View);
        }
    }

    bool IsValid() const
    {
        return Scene != nullptr && RenderTarget != nullptr && !Views.IsEmpty();
    }

    FScene* Scene = nullptr;
    FRenderTargetResource* RenderTarget = nullptr;
    TArray<FSceneView> Views;
    float DeltaSeconds = 0.0f;
};
