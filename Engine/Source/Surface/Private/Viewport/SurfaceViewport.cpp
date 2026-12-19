#include "Viewport/SurfaceViewport.h"

#include "Core.h"

FSurfaceViewport::~FSurfaceViewport()
{
    DestroySurfaceViewport();
}

bool FSurfaceViewport::CreateSurfaceViewport(
    FRenderTargetResource& InTarget,
    const FSurfaceViewportDefinition& InDefinition)
{
    DestroySurfaceViewport();

    if (!InTarget.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] Cannot create a viewport over an invalid render target.");
        return false;
    }

    Target = &InTarget;
    Definition = InDefinition;

    if (Definition.Rect.IsEmpty())
    {
        Definition.Rect = InTarget.GetRect();
    }
    else
    {
        ClampRectToTarget();
    }

    Pass = Target->CreatePass(Definition.DebugName.CStr());
    if (!Pass.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] Failed to create the viewport render pass.");
        Target = nullptr;
        return false;
    }

    return true;
}

void FSurfaceViewport::DestroySurfaceViewport()
{
    Pass.Reset();
    Target = nullptr;
    Definition.Rect = FIntRect();
}

void FSurfaceViewport::Render(FSurfaceRenderContext& Context)
{
    (void)Context;

    if (!IsViewportValid())
    {
        return;
    }

    Pass->SetClearColor(Definition.ClearColor);
    if (!BeginSurfacePass())
    {
        return;
    }

    EndSurfacePass();
}

bool FSurfaceViewport::IsViewportValid() const
{
    return Target != nullptr
        && Target->IsValid()
        && Pass.IsValid()
        && !Definition.Rect.IsEmpty();
}

void FSurfaceViewport::OnSurfaceResized(const FIntPoint& NewSurfaceSize)
{
    if (!Target || NewSurfaceSize.X <= 0 || NewSurfaceSize.Y <= 0)
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.bFillSurface)
    {
        Definition.Rect = FIntRect(0, 0, NewSurfaceSize.X, NewSurfaceSize.Y);
        return;
    }

    ClampRectToTarget();
}

bool FSurfaceViewport::BeginSurfacePass()
{
    if (!Target || !Pass.IsValid())
    {
        return false;
    }

    Pass->Begin(*Target, Definition.Rect);
    return true;
}

void FSurfaceViewport::EndSurfacePass()
{
    if (Pass.IsValid())
    {
        Pass->End();
    }
}

void FSurfaceViewport::ClampRectToTarget()
{
    if (!Target)
    {
        Definition.Rect = FIntRect();
        return;
    }

    const FIntRect TargetRect = Target->GetRect();
    if (Definition.Rect.Min.X >= TargetRect.Max.X || Definition.Rect.Min.Y >= TargetRect.Max.Y)
    {
        Definition.Rect = FIntRect();
        return;
    }

    Definition.Rect.Min.X = Definition.Rect.Min.X < 0 ? 0 : Definition.Rect.Min.X;
    Definition.Rect.Min.Y = Definition.Rect.Min.Y < 0 ? 0 : Definition.Rect.Min.Y;

    if (Definition.Rect.Max.X > TargetRect.Max.X)
    {
        Definition.Rect.Max.X = TargetRect.Max.X;
    }
    if (Definition.Rect.Max.Y > TargetRect.Max.Y)
    {
        Definition.Rect.Max.Y = TargetRect.Max.Y;
    }
}
