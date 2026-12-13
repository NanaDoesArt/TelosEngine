#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/String.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "RenderCore/Renderer.h"
#include "RenderCore/RenderTargetResource.h"
#include "Templates/SmartPointer.h"

// ==============================================================================
// Surface-owned viewport contracts.
//
// Surface decides what a viewport *is* in surface space: a rectangle over a render
// target, a clear color, a sort order, and an input region. It does not know what a
// viewport renders. The scene viewport in Engine implements the same contract and
// supplies scene-specific behavior.
// ==============================================================================
struct FSurfaceViewportDefinition
{
    FString DebugName = "SurfaceViewport";

    // Surface-pixel rectangle. An empty rectangle means "the whole target".
    FIntRect Rect;

    FLinearColor ClearColor{ 0.10f, 0.12f, 0.16f, 1.0f };

    // When true, the viewport follows its parent surface size on resize.
    bool bFillSurface = false;

    int32_t SortOrder = 10;
};

class Surface_API ISurfaceViewport : public IRenderLayer
{
public:
    ~ISurfaceViewport() override = default;

    virtual const FSurfaceViewportDefinition& GetViewportDefinition() const = 0;
    virtual FIntRect GetViewportRect() const = 0;
    virtual bool IsViewportValid() const = 0;

    // Called by the Surface viewport manager after the parent surface changed size.
    virtual void OnSurfaceResized(const FIntPoint& NewSurfaceSize) = 0;

    // Surface-space point is relative to the viewport's top-left corner. Return true
    // when the viewport consumed the event.
    virtual bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint& LocalPoint) = 0;
};

// ==============================================================================
// Base implementation for a viewport that only paints its clear color.
//
// Scene viewports implement ISurfaceViewport directly because they need their own
// scene renderer and input policy. This type is the reusable Surface-side default.
// ==============================================================================
class Surface_API FSurfaceViewport : public ISurfaceViewport
{
public:
    FSurfaceViewport() = default;
    ~FSurfaceViewport() override;

    FSurfaceViewport(const FSurfaceViewport&) = delete;
    FSurfaceViewport& operator=(const FSurfaceViewport&) = delete;

    bool CreateSurfaceViewport(
        FRenderTargetResource& InTarget,
        const FSurfaceViewportDefinition& InDefinition);
    void DestroySurfaceViewport();

    // IRenderLayer
    const char* GetLayerName() const override { return Definition.DebugName.CStr(); }
    int32_t GetSortOrder() const override { return Definition.SortOrder; }
    void Render(FRenderContext& Context) override;

    // ISurfaceViewport
    const FSurfaceViewportDefinition& GetViewportDefinition() const override { return Definition; }
    FIntRect GetViewportRect() const override { return Definition.Rect; }
    bool IsViewportValid() const override;
    void OnSurfaceResized(const FIntPoint& NewSurfaceSize) override;
    bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint& LocalPoint) override
    {
        (void)Event;
        (void)LocalPoint;
        return false;
    }

    void SetRect(const FIntRect& InRect) { Definition.Rect = InRect; }
    void SetClearColor(const FLinearColor& InColor) { Definition.ClearColor = InColor; }

    FRenderTargetResource* GetRenderTargetResource() const { return Target; }

protected:
    bool BeginSurfacePass();
    void EndSurfacePass();
    FRenderPass* GetRenderPass() const { return Pass.Get(); }

private:
    void ClampRectToTarget();

    FRenderTargetResource* Target = nullptr;
    FSurfaceViewportDefinition Definition;
    TUniquePtr<FRenderPass> Pass;
};
