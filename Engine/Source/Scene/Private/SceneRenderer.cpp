#include "Scene/SceneRenderer.h"

#include "RenderCore/Renderer.h"
#include "Scene/Scene.h"

FSceneRenderer::~FSceneRenderer() = default;

void FSceneRenderer::RenderViewFamily(
    FRenderContext& Context,
    const FSceneViewFamily& ViewFamily)
{
    if (!ViewFamily.IsValid() || ViewFamily.RenderTarget != &Context.Target || !ViewFamily.Scene)
        return;

    TArray<const FScenePrimitive*> VisiblePrimitives;
    for (const FSceneView& View : ViewFamily.Views)
    {
        if (!View.IsValid())
            continue;

        Context.Pass.Begin(Context.Target, View.ViewRect);
        Context.Pass.SetClearColor(View.BackgroundColor);
        Context.Pass.Clear();

        VisiblePrimitives.Empty();
        ViewFamily.Scene->GatherVisiblePrimitives(View.VisibilityMask, VisiblePrimitives);

        for (const FScenePrimitive* Primitive : VisiblePrimitives)
        {
            if (!Primitive || !Primitive->IsRenderable()
                || (Primitive->bHasBounds && !View.IntersectsSphere(Primitive->BoundsCenter, Primitive->BoundsRadius)))
                continue;

            Context.Pass.SetPipelineState(Primitive->PipelineState);
            Context.Pass.BindProgram(*Primitive->Program);
            Context.Pass.BindVertexBuffer(*Primitive->VertexBuffer);

            if (Primitive->ViewProjectionUniform)
                Context.Pass.SetUniform(
                    *Primitive->ViewProjectionUniform,
                    &View.ViewProjectionMatrix,
                    1);

            if (Primitive->WorldTransformUniform)
                Context.Pass.SetUniform(
                    *Primitive->WorldTransformUniform,
                    Primitive->WorldTransform,
                    1);

            if (Primitive->BaseColorSampler && Primitive->BaseColorTexture
                && Primitive->BaseColorTexture->IsValid())
            {
                Context.Pass.BindTexture(
                    0,
                    *Primitive->BaseColorSampler,
                    *Primitive->BaseColorTexture);
            }

            if (Primitive->IndexCount > 0)
            {
                Context.Pass.BindIndexBuffer(*Primitive->IndexBuffer);
                Context.Pass.DrawIndexed(Primitive->IndexCount, Primitive->FirstIndex);
            }
            else
            {
                Context.Pass.Draw(Primitive->VertexCount, Primitive->FirstVertex);
            }
        }

        Context.Pass.End();
    }
}
