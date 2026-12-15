#pragma once

#include "EngineAPI.h"
#include "Containers/Array.h"
#include "Input/SurfaceInputHandler.h"
#include "Math/IntPoint.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"
#include "Viewport/SurfaceViewport.h"

class FSceneViewport;
class SurfaceWindow;
class RWorld;

// ==============================================================================
// Scene-side viewport manager.
//
// This is the complex manager behind a Surface window's input handler. It owns the
// window's scene viewports, creates them over the window's renderer target,
// registers each viewport with the window's Surface viewport manager, and applies
// scene-specific input policy (focus, selection, future camera input).
//
// Surface does the window-level routing and rect hit-testing; this manager decides
// what a hit viewport does with the event.
// ==============================================================================
class Engine_API FSceneViewportManager final : public ISurfaceInputHandler
{
public:
    FSceneViewportManager() = default;
    ~FSceneViewportManager() override;

    FSceneViewportManager(const FSceneViewportManager&) = delete;
    FSceneViewportManager& operator=(const FSceneViewportManager&) = delete;

    // Creates a viewport over the window's render target, registers it as a Surface
    // viewport, and makes this manager the window's input handler when it has none.
    TSharedPtr<FSceneViewport> CreateViewport(
        SurfaceWindow& Window,
        const FSurfaceViewportDefinition& Definition,
        RWorld* InWorld = nullptr);

    bool DestroyViewport(FSceneViewport& Viewport);
    void DestroyAllViewports();

    // ISurfaceInputHandler
    bool OnSurfaceInput(const FApplicationEvent& Event, SurfaceWindow& Window) override;
    void OnSurfaceWindowDestroyed(SurfaceWindow& Window) override;

    // Called by a scene viewport after Surface routed an event to it.
    void HandleViewportInput(
        FSceneViewport& Viewport,
        const FApplicationEvent& Event,
        const FIntPoint& LocalPoint);

    FSceneViewport* GetViewportUnderPoint(
        SurfaceWindow& Window,
        float WindowX,
        float WindowY) const;

    FSceneViewport* GetFocusedViewport() const;
    const TArray<TSharedRef<FSceneViewport>>& GetViewports() const { return Viewports; }

private:
    struct FViewportEntry
    {
        TSharedRef<FSceneViewport> Viewport;
        SurfaceWindow* Window = nullptr;
        FDelegateHandle InputHandle;
    };

    void ClearFocus();
    void SetFocusedViewport(FSceneViewport* Viewport);

    TArray<FViewportEntry> Entries;
    TArray<TSharedRef<FSceneViewport>> Viewports;
};
