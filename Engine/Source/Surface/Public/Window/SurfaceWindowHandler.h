#pragma once

#include "SurfaceAPI.h"

#include <cstdint>

struct FApplicationEvent;
class SurfaceWindow;

// Optional Engine-side lifecycle observer for a Surface window. Input itself is
// routed exclusively through FSurfaceViewportManager and ISurfaceInputTarget.
class Surface_API ISurfaceWindowHandler
{
public:
    virtual ~ISurfaceWindowHandler() = default;

    // Return true to allow the window to close, false to keep it open.
    // The default preserves native close-button behavior.
    virtual bool OnSurfaceWindowCloseRequested(SurfaceWindow& Window)
    {
        (void)Window;
        return true;
    }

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
