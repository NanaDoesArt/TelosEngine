#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"

class FRenderer;
class ISurfaceViewport;

// ==============================================================================
// Surface-side viewport manager for one window.
//
// This is the "complex" Surface viewport object: it owns the window's ordered
// viewport list, keeps it in sync with the window renderer, hit-tests viewports in
// surface-pixel space, and forwards input top-down. It does not render anything and
// does not know what a viewport contains; the scene viewport manager supplies that
// policy through ISurfaceViewport.
// ==============================================================================
class Surface_API FSurfaceViewportManager
{
public:
    explicit FSurfaceViewportManager(FRenderer& InRenderer);
    ~FSurfaceViewportManager();

    FSurfaceViewportManager(const FSurfaceViewportManager&) = delete;
    FSurfaceViewportManager& operator=(const FSurfaceViewportManager&) = delete;

    void AddViewport(ISurfaceViewport& Viewport);
    bool RemoveViewport(ISurfaceViewport& Viewport);
    void RemoveAllViewports();

    bool ContainsViewport(const ISurfaceViewport* Viewport) const;
    const TArray<ISurfaceViewport*>& GetViewports() const { return Viewports; }

    // Surface-pixel point, topmost first (later sort order wins ties).
    ISurfaceViewport* FindViewportAt(const FIntPoint& SurfacePoint) const;

    // Forwards a surface-pixel point to the topmost viewport that consumes it.
    bool RouteSurfaceInput(const FApplicationEvent& Event, const FIntPoint& SurfacePoint) const;

    // Notifies every viewport that its parent surface changed size.
    void ResizeViewports(const FIntPoint& NewSurfaceSize);

private:
    int32_t FindInsertIndex(int32_t SortOrder) const;

    FRenderer& Renderer;
    TArray<ISurfaceViewport*> Viewports;
};
