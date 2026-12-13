#pragma once

#include "SceneAPI.h"
#include "Math/Color.h"
#include "Math/IntRect.h"

struct FRenderContext;

// ==============================================================================
// Scene renderer.
//
// One scene renderer is responsible for the scene content of one scene viewport.
// It is a renderer-layer object: it receives an FRenderContext and submits work
// through renderer/RDG abstractions, never through Engine or RHI types directly.
//
// The current slice has no scene content yet, so RenderView deliberately does
// nothing beyond establishing the ownership boundary.
// ==============================================================================
class Scene_API FSceneRenderer
{
public:
    FSceneRenderer() = default;
    ~FSceneRenderer();

    FSceneRenderer(const FSceneRenderer&) = delete;
    FSceneRenderer& operator=(const FSceneRenderer&) = delete;

    void RenderView(FRenderContext& Context, const FLinearColor& ClearColor);
};
