#pragma once

#include "SceneAPI.h"
#include "Containers/Array.h"
#include "Scene/SceneView.h"

class FRenderTargetResource;\nclass FScene;

// A group of views rendered as one scene submission.
//
// A family shares a render target and frame timing. Views may represent separate
// cameras, editor panes, or stereo eyes. It deliberately contains no Surface
// window or RHI/backend state.
struct Scene_API FSceneViewFamily
{
    explicit FSceneViewFamily(FRenderTargetResource& InRenderTarget, float InDeltaSeconds = 0.0f)
        : RenderTarget(&InRenderTarget)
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

    FScene* Scene = nullptr; // Non-owning; the world owns the scene.\n    FRenderTargetResource* RenderTarget = nullptr; // Non-owning for this submission.
    TArray<FSceneView> Views;
    float DeltaSeconds = 0.0f;
};
