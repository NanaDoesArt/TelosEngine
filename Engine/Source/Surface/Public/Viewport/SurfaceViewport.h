#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Input/SurfaceInputTarget.h"
#include "Containers/String.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Content/SurfaceCoordinateSpace.h"
#include "Math/IntRect.h"
#include "Render/SurfaceCompositor.h"
#include "RenderCore/RenderTargetResource.h"
#include "Templates/SmartPointer.h"

// A Surface viewport describes an area in a window's composition and input space.
// It does not describe a scene view; Engine scene viewports are rendered separately.
struct FSurfaceViewportDefinition
{
    FString DebugName = "SurfaceViewport";
    FIntRect Rect;
    FLinearColor ClearColor{ 0.10f, 0.12f, 0.16f, 1.0f };
    bool bFillSurface = false;
    int32_t SortOrder = 10;
    // Independent from visual composition order; higher input priority is hit-tested first.
    int32_t InputPriority = 10;
    ESurfaceInputPolicy InputPolicy = ESurfaceInputPolicy::Handle;
};

class Surface_API ISurfaceViewport : public ISurfaceRenderLayer, public ISurfaceInputTarget
{
public:
    ~ISurfaceViewport() override = default;

    virtual const FSurfaceViewportDefinition& GetViewportDefinition() const = 0;
    virtual FIntRect GetViewportRect() const = 0;
    bool IsInputTargetValid() const override { return IsViewportValid(); }
    FIntRect GetInputRect() const override { return GetViewportRect(); }
    int32_t GetInputPriority() const override { return GetViewportDefinition().InputPriority; }
    ESurfaceInputPolicy GetInputPolicy(const FApplicationEvent&, const FIntPoint&) const override
    {
        return GetViewportDefinition().InputPolicy;
    }
    virtual bool IsViewportValid() const = 0;
    virtual void OnSurfaceResized(const FSurfaceCoordinateSpace& CoordinateSpace) = 0;
    virtual bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint& LocalPoint) = 0;
    void OnSurfaceFocusChanged(bool bFocused) override { (void)bFocused; }
};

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

    const char* GetLayerName() const override { return Definition.DebugName.CStr(); }
    int32_t GetSortOrder() const override { return Definition.SortOrder; }
    void Render(FSurfaceRenderContext& Context) override;
    bool AddToRenderGraph(
        FRDGBuilder& Graph,
        FSurfaceRenderContext& Context,
        FRDGTextureRef Output,
        bool bFinalLayer,
        bool bClearBeforeDraw) override;

    const FSurfaceViewportDefinition& GetViewportDefinition() const override { return Definition; }
    FIntRect GetViewportRect() const override { return Definition.Rect; }
    bool IsViewportValid() const override;
    void OnSurfaceResized(const FSurfaceCoordinateSpace& CoordinateSpace) override;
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
    bool BeginSurfacePass(const FSurfaceRenderContext& Context);
    void EndSurfacePass();
    FRenderPass* GetRenderPass() const { return Pass.Get(); }

private:
    void ClampRectToTarget(const FIntPoint& LogicalSize);

    FRenderTargetResource* Target = nullptr;
    FSurfaceViewportDefinition Definition;
    TUniquePtr<FRenderPass> Pass;
};
