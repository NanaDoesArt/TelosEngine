#pragma once

#include "EngineAPI.h"
#include "Engine/Viewport.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"
#include "Viewport/SurfaceViewport.h"

class FSceneRenderer;
class FRenderPass;
class FRenderTargetResource;
class RWorld;

// ==============================================================================
 // A scene viewport is an Engine render target and a Surface drawable/input region.
// It selects a world; the world's active camera supplies immutable view parameters.
// Surface remains responsible for window lifetime, composition, and hit testing.
// ==============================================================================
class Engine_API FSceneViewport final : public FViewport, public ISurfaceViewport
{
public:
    FSceneViewport();
    ~FSceneViewport() override;

    bool Create(FRenderTargetResource& InResource, const FSurfaceViewportDefinition& InDefinition);
    void Destroy();

    void SetWorld(RWorld* InWorld) { World = InWorld; }
    RWorld* GetWorld() const { return World; }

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

    using FInputHandler = TDelegate<bool(const FApplicationEvent&, const FIntPoint&)>;
    void SetInputHandler(FInputHandler&& InHandler) { InputHandler = eastl::move(InHandler); }

private:
    void ClampRectToTarget();

    FSurfaceViewportDefinition Definition;
    TUniquePtr<FSceneRenderer> SceneRenderer;
    TUniquePtr<FRenderPass> Pass;
    FInputHandler InputHandler;
    RWorld* World = nullptr; // Non-owning; Engine owns world lifetime.
    bool bFocused = false;
};
