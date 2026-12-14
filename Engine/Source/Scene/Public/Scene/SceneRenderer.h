#pragma once

#include "SceneAPI.h"
#include "Scene/SceneViewFamily.h"

struct FRenderContext;

// Scene renderer consumes a view family and submits scene work through RenderCore.
// It does not own the target, the views, or any RHI device/backend objects.
class Scene_API FSceneRenderer
{
public:
    FSceneRenderer() = default;
    ~FSceneRenderer();

    FSceneRenderer(const FSceneRenderer&) = delete;
    FSceneRenderer& operator=(const FSceneRenderer&) = delete;

    void RenderViewFamily(FRenderContext& Context, const FSceneViewFamily& ViewFamily);
};
