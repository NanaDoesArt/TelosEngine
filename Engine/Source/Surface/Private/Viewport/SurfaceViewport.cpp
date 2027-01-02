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
    if (!BeginSurfacePass(Context))
    {
        return;
    }

    EndSurfacePass();
}

bool FSurfaceViewport::AddToRenderGraph(
    FRDGBuilder& Graph,
    FSurfaceRenderContext& Context,
    FRDGTextureRef Output,
    bool bFinalLayer,
    bool bClearBeforeDraw)
{
    (void)bClearBeforeDraw;
    if (!IsViewportValid() || &Context.Target != Target || !Output)
        return false;

    FIntRect PhysicalRect = Definition.Rect;
    if (Context.CoordinateSpace.LogicalSize.X > 0 && Context.CoordinateSpace.LogicalSize.Y > 0)
    {
        const float ScaleX = static_cast<float>(Target->GetWidth()) / Context.CoordinateSpace.LogicalSize.X;
        const float ScaleY = static_cast<float>(Target->GetHeight()) / Context.CoordinateSpace.LogicalSize.Y;
        PhysicalRect = FIntRect(
            static_cast<int32_t>(Definition.Rect.Min.X * ScaleX),
            static_cast<int32_t>(Definition.Rect.Min.Y * ScaleY),
            static_cast<int32_t>(Definition.Rect.Max.X * ScaleX),
            static_cast<int32_t>(Definition.Rect.Max.Y * ScaleY));
    }

    FRDGPassDesc PassDesc;
    PassDesc.Name = Definition.DebugName;
    PassDesc.Type = ERDGPassType::Graphics;
    FRDGTextureAccess& OutputAccess = PassDesc.Textures.Emplace();
    OutputAccess.Texture = Output;
    OutputAccess.Access = ERDGResourceAccess::Write;
    OutputAccess.State = ERHIResourceState::ShaderResource;
    PassDesc.Execute.BindLambda(
        [this, Output, PhysicalRect, bFinalLayer](FRDGPassContext& PassContext)
        {
            FRenderTargetResource* RenderTarget = PassContext.GetRenderTargetResource(Output);
            if (!RenderTarget || !RenderTarget->GetPrimaryPass())
                return false;
            RenderTarget->GetPrimaryPass()->SetClearColor(Definition.ClearColor);
            if (!PassContext.BeginRenderPass(Output, PhysicalRect, true))
                return false;
            return PassContext.EndRenderPass(bFinalLayer);
        });
    return Graph.AddPass(PassDesc);
}

bool FSurfaceViewport::IsViewportValid() const
{
    return Target != nullptr
        && Target->IsValid()
        && Pass.IsValid()
        && !Definition.Rect.IsEmpty();
}

void FSurfaceViewport::OnSurfaceResized(const FSurfaceCoordinateSpace& CoordinateSpace)
{
    const FIntPoint& NewSurfaceSize = CoordinateSpace.LogicalSize;
    if (!Target || !CoordinateSpace.IsValid())
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.bFillSurface)
    {
        Definition.Rect = FIntRect(0, 0, NewSurfaceSize.X, NewSurfaceSize.Y);
        return;
    }

    ClampRectToTarget(NewSurfaceSize);
}

bool FSurfaceViewport::BeginSurfacePass(const FSurfaceRenderContext& Context)
{
    if (!Target || !Pass.IsValid())
    {
        return false;
    }

    FIntRect PhysicalRect = Definition.Rect;
    if (Context.CoordinateSpace.LogicalSize.X > 0 && Context.CoordinateSpace.LogicalSize.Y > 0)
    {
        const float ScaleX = static_cast<float>(Target->GetWidth()) / Context.CoordinateSpace.LogicalSize.X;
        const float ScaleY = static_cast<float>(Target->GetHeight()) / Context.CoordinateSpace.LogicalSize.Y;
        PhysicalRect = FIntRect(
            static_cast<int32_t>(Definition.Rect.Min.X * ScaleX),
            static_cast<int32_t>(Definition.Rect.Min.Y * ScaleY),
            static_cast<int32_t>(Definition.Rect.Max.X * ScaleX),
            static_cast<int32_t>(Definition.Rect.Max.Y * ScaleY));
    }
    // Propagate pass setup failure so callers never attempt to end a pass
    // that did not begin recording.
    return Pass->Begin(*Target, PhysicalRect);
}

void FSurfaceViewport::EndSurfacePass()
{
    if (Pass.IsValid())
    {
        Pass->End();
    }
}

void FSurfaceViewport::ClampRectToTarget(const FIntPoint& LogicalSize)
{
    if (LogicalSize.X <= 0 || LogicalSize.Y <= 0)
    {
        Definition.Rect = FIntRect();
        return;
    }

    const FIntRect TargetRect(0, 0, LogicalSize.X, LogicalSize.Y);
    if (Definition.Rect.Min.X >= TargetRect.Max.X
        || Definition.Rect.Min.Y >= TargetRect.Max.Y
        || Definition.Rect.Max.X <= TargetRect.Min.X
        || Definition.Rect.Max.Y <= TargetRect.Min.Y)
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.Rect.Min.X < TargetRect.Min.X)
        Definition.Rect.Min.X = TargetRect.Min.X;
    if (Definition.Rect.Min.Y < TargetRect.Min.Y)
        Definition.Rect.Min.Y = TargetRect.Min.Y;
    if (Definition.Rect.Max.X > TargetRect.Max.X)
        Definition.Rect.Max.X = TargetRect.Max.X;
    if (Definition.Rect.Max.Y > TargetRect.Max.Y)
        Definition.Rect.Max.Y = TargetRect.Max.Y;

    // Clamping can collapse a partially out-of-bounds rectangle to zero area.
    if (Definition.Rect.Min.X >= Definition.Rect.Max.X
        || Definition.Rect.Min.Y >= Definition.Rect.Max.Y)
    {
        Definition.Rect = FIntRect();
    }
}
