#pragma once

#include "SurfaceAPI.h"

#include <cstdint>

struct FApplicationEvent;
class SurfaceWindow;

// Implemented by the layer that wants a Surface window's routed input. The scene
// viewport manager is the first implementation; game code can be another.
class Surface_API ISurfaceInputHandler
{
public:
    virtual ~ISurfaceInputHandler() = default;

    // Window-space coordinates in the event are already relative to the window.
    // Return true when the handler consumed the event.
    virtual bool OnSurfaceInput(const FApplicationEvent& Event, SurfaceWindow& Window) = 0;

    // Called after the window render target has a new pixel size. Handlers that own
    // viewports adjust their rectangles here; the default does nothing.
    virtual void OnSurfaceResize(SurfaceWindow& Window, uint32_t Width, uint32_t Height)
    {
        (void)Window;
        (void)Width;
        (void)Height;
    }

    // Called before a window's render objects and native window are destroyed. Handlers
    // that own viewports over that window release them here, while their passes are
    // still backed by a live device. The default does nothing.
    virtual void OnSurfaceWindowDestroyed(SurfaceWindow& Window)
    {
        (void)Window;
    }
};
