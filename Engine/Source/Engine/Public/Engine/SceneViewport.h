#pragma once

#include "EngineAPI.h"
#include "Engine/Viewport.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Templates/SmartPointer.h"
#include "Viewport/SurfaceViewport.h"

class FSceneRenderer;
class FSceneViewportManager;
class FRenderPass;
class FRenderTargetResource;

// ==============================================================================
// A scene viewport.
//
// It is both an Engine FViewport (a window-backed render target) and a Surface
// ISurfaceViewport (the Surface layer's drawable/input region). It adds the
// scene-side state a scene viewport manager needs: its own render pass, a scene
// renderer, focus, and a link back to the manager that owns input policy.
//
// It is not a window and does not own platform input. FSceneViewportManager owns the
// policy; Surface owns hit-testing and window lifetime.
// ==============================================================================
class Engine_API FSceneViewport final : public FViewport, public ISurfaceViewport
{
public:
    FSceneViewport() = default;
    ~FSceneViewport() override;

    bool Create(FRenderTargetResource& InResource, const FSurfaceViewportDefinition& InDefinition);
    void Destroy();

    // IRenderLayer
    const char* GetLayerName() const override { return Definition.DebugName.CStr(); }
    int32_t GetSortOrder() const override { return Definition.SortOrder; }
    void Render(FRenderContext& Context) override;

    // ISurfaceViewport
    const FSurfaceViewportDefinition& GetViewportDefinition() const override { return Definition; }
    FIntRect GetViewportRect() const override { return GetRect(); }
    bool IsViewportValid() const override;
    void OnSurfaceResized(const FIntPoint& NewSurfaceSize) override;
    bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint& LocalPoint) override;

    void SetFocused(bool bInFocused) { bFocused = bInFocused; }
    bool IsFocused() const { return bFocused; }

    void SetSceneViewportManager(FSceneViewportManager* InManager) { Manager = InManager; }
    FSceneViewportManager* GetSceneViewportManager() const { return Manager; }

private:
    void ClampRectToTarget();

    FSurfaceViewportDefinition Definition;
    TUniquePtr<FSceneRenderer> SceneRenderer;
    TUniquePtr<FRenderPass> Pass;
    FSceneViewportManager* Manager = nullptr;
    bool bFocused = false;
};
