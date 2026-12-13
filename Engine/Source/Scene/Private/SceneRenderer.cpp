#include "Scene/SceneRenderer.h"

#include "RenderCore/Renderer.h"

FSceneRenderer::~FSceneRenderer() = default;

void FSceneRenderer::RenderViewFamily(
    FRenderContext& Context,
    const FSceneViewFamily& ViewFamily)
{
    if (!ViewFamily.IsValid() || ViewFamily.RenderTarget != &Context.Target || !ViewFamily.Scene)
    {
        return;
    }

    // Each view owns a rectangle in the shared target. Begin/end per view keeps
    // viewport/scissor state local and lets multiple views share one submission.
    for (const FSceneView& View : ViewFamily.Views)
    {
        if (!View.IsValid())
        {
            continue;
        }

        Context.Pass.Begin(Context.Target, View.ViewRect);
        Context.Pass.SetClearColor(View.BackgroundColor);
        Context.Pass.Clear();

        // Primitive gathering and draw submission will be added here. This is the
        // stable view-family boundary for visibility and render-graph integration.
        Context.Pass.End();
    }
}
