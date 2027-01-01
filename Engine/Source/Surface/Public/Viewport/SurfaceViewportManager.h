#pragma once

#include "SurfaceAPI.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"

class FSurfaceCompositor;
class FSurfaceInputRouter;
class ISurfaceViewport;

// Owns viewport membership, composition ordering, and resize notifications.
// Input policy and focus/capture state live in FSurfaceInputRouter.
class Surface_API FSurfaceViewportManager
{
public:
    FSurfaceViewportManager(
        FSurfaceCompositor& InCompositor,
        FSurfaceInputRouter& InInputRouter);
    ~FSurfaceViewportManager();

    FSurfaceViewportManager(const FSurfaceViewportManager&) = delete;
    FSurfaceViewportManager& operator=(const FSurfaceViewportManager&) = delete;

    void AddViewport(ISurfaceViewport& Viewport);
    bool RemoveViewport(ISurfaceViewport& Viewport);
    void RemoveAllViewports();

    bool ContainsViewport(const ISurfaceViewport* Viewport) const;
    const TArray<ISurfaceViewport*>& GetViewports() const { return Viewports; }
    void ResizeViewports(const FIntPoint& NewSurfaceSize);

private:
    int32_t FindInsertIndex(int32_t SortOrder) const;

    FSurfaceCompositor& Compositor;
    FSurfaceInputRouter& InputRouter;
    TArray<ISurfaceViewport*> Viewports;
    FIntPoint LogicalSize;
};
