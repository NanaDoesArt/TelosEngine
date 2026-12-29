#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"

class FSurfaceCompositor;
class ISurfaceViewport;

class Surface_API FSurfaceViewportManager
{
public:
    explicit FSurfaceViewportManager(FSurfaceCompositor& InCompositor);
    ~FSurfaceViewportManager();

    FSurfaceViewportManager(const FSurfaceViewportManager&) = delete;
    FSurfaceViewportManager& operator=(const FSurfaceViewportManager&) = delete;

    void AddViewport(ISurfaceViewport& Viewport);
    bool RemoveViewport(ISurfaceViewport& Viewport);
    void RemoveAllViewports();

    bool ContainsViewport(const ISurfaceViewport* Viewport) const;
    const TArray<ISurfaceViewport*>& GetViewports() const { return Viewports; }
    ISurfaceViewport* FindViewportAt(const FIntPoint& SurfacePoint) const;
    bool RouteSurfaceInput(const FApplicationEvent& Event, const FIntPoint& SurfacePoint, bool bPointerCaptured = false);
    ISurfaceViewport* GetFocusedViewport() const { return FocusedViewport; }
    void ClearInputFocus();
    void ResizeViewports(const FIntPoint& NewSurfaceSize);
    void SetCoordinateSpace(const FIntPoint& PhysicalSize, const FIntPoint& LogicalSize);

private:
    int32_t FindInsertIndex(int32_t SortOrder) const;

    FSurfaceCompositor& Compositor;
    TArray<ISurfaceViewport*> Viewports;
    ISurfaceViewport* FocusedViewport = nullptr;
    FIntPoint PhysicalSize;
    FIntPoint LogicalSize;
};
