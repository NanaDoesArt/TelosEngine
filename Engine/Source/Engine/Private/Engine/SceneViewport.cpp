#include "Engine/SceneViewport.h"

#include "Core.h"
#include "Engine/SceneViewportManager.h"
#include "RenderCore/RenderTargetResource.h"
#include "Scene/SceneRenderer.h"
#include "Scene/SceneViewFamily.h"

FSceneViewport::~FSceneViewport()
{
    Destroy();
}

bool FSceneViewport::Create(FRenderTargetResource& InResource, const FSurfaceViewportDefinition& InDefinition)
{
    Destroy();

    if (!InResource.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport over an invalid render target.");
        return false;
    }

    SetRenderTargetResource(&InResource);
    if (!FViewport::IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport without valid render-target state.");
        return false;
    }

    Definition = InDefinition;

    if (Definition.Rect.IsEmpty())
    {
        Definition.Rect = InResource.GetRect();
    }
    else
    {
        ClampRectToTarget();
    }
    SetRect(Definition.Rect);

    Pass = InResource.CreatePass(Definition.DebugName.CStr());
    if (!Pass.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the scene viewport render pass.");
        SetRenderTargetResource(nullptr);
        return false;
    }

    SceneRenderer = MakeUnique<FSceneRenderer>();
    return true;
}

void FSceneViewport::Destroy()
{
    SceneRenderer.Reset();
    Pass.Reset();
    bFocused = false;
    Manager = nullptr;
    SetRenderTargetResource(nullptr);
    Definition.Rect = FIntRect();
}

void FSceneViewport::Render(FRenderContext& Context)
{
    if (!IsViewportValid())
    {
        return;
    }

    FRenderTargetResource* Resource = GetRenderTargetResource();
    if (!Resource || !Pass.IsValid())
    {
        return;
    }

    // Translate the engine-facing viewport state into a renderer-facing view.
    // SceneRenderer owns the pass scope for each view in the family.
    FSceneView View;
    View.ViewRect = GetRect();
    View.BackgroundColor = Definition.ClearColor;

    FSceneViewFamily ViewFamily(*Resource, Context.DeltaSeconds);
    ViewFamily.AddView(View);

    FRenderContext ViewContext{
        *Resource,
        GetRect(),
        *Pass.Get(),
        Context.DeltaSeconds
    };

    if (SceneRenderer)
    {
        SceneRenderer->RenderViewFamily(ViewContext, ViewFamily);
    }
}

bool FSceneViewport::IsViewportValid() const
{
    return FViewport::IsValid() && Pass.IsValid() && !GetRect().IsEmpty();
}

void FSceneViewport::OnSurfaceResized(const FIntPoint& NewSurfaceSize)
{
    if (NewSurfaceSize.X <= 0 || NewSurfaceSize.Y <= 0)
    {
        Resize(0, 0);
        Definition.Rect = FIntRect();
        SetRect(Definition.Rect);
        return;
    }

    Resize(
        static_cast<uint32_t>(NewSurfaceSize.X),
        static_cast<uint32_t>(NewSurfaceSize.Y));

    if (Definition.bFillSurface)
    {
        Definition.Rect = FIntRect(0, 0, NewSurfaceSize.X, NewSurfaceSize.Y);
    }
    else
    {
        ClampRectToTarget();
    }

    SetRect(Definition.Rect);
}

bool FSceneViewport::OnSurfaceInput(
    const FApplicationEvent& Event,
    const FIntPoint& LocalPoint)
{
    return Manager ? Manager->HandleViewportInput(*this, Event, LocalPoint) : false;
}

void FSceneViewport::ClampRectToTarget()
{
    const FIntPoint Size = GetSizeXY();
    if (Size.X <= 0 || Size.Y <= 0)
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.Rect.Min.X < 0)
    {
        Definition.Rect.Min.X = 0;
    }
    if (Definition.Rect.Min.Y < 0)
    {
        Definition.Rect.Min.Y = 0;
    }
    if (Definition.Rect.Max.X > Size.X)
    {
        Definition.Rect.Max.X = Size.X;
    }
    if (Definition.Rect.Max.Y > Size.Y)
    {
        Definition.Rect.Max.Y = Size.Y;
    }

    if (Definition.Rect.Min.X >= Definition.Rect.Max.X
        || Definition.Rect.Min.Y >= Definition.Rect.Max.Y)
    {
        Definition.Rect = FIntRect();
    }
}
