#include "Scene/SceneRenderer.h"

#include "RenderCore/Renderer.h"

FSceneRenderer::~FSceneRenderer() = default;

void FSceneRenderer::RenderView(FRenderContext& Context, const FLinearColor& ClearColor)
{
    // The scene viewport already bound the pass to its rectangle. Clear here so a
    // future scene renderer owns the whole scene draw, including the background.
    Context.Pass.SetClearColor(ClearColor);
    Context.Pass.Clear();
}
