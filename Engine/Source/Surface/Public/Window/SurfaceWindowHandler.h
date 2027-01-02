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

    // Called when native keyboard focus changes for this window.
    virtual void OnSurfaceWindowFocusChanged(SurfaceWindow& Window, bool bFocused)
    {
        (void)Window;
        (void)bFocused;
    }

    virtual void OnSurfaceWindowMinimized(SurfaceWindow& Window)
    {
        (void)Window;
    }

    virtual void OnSurfaceWindowMaximized(SurfaceWindow& Window)
    {
        (void)Window;
    }

    virtual void OnSurfaceWindowRestored(SurfaceWindow& Window)
    {
        (void)Window;
    }

    // Position is reported in the platform's screen-coordinate space.
    virtual void OnSurfaceWindowMoved(SurfaceWindow& Window, int32_t X, int32_t Y)
    {
        (void)Window;
        (void)X;
        (void)Y;
    }

    virtual void OnSurfaceWindowFullscreenChanged(
        SurfaceWindow& Window, bool bFullscreen)
    {
        (void)Window;
        (void)bFullscreen;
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
