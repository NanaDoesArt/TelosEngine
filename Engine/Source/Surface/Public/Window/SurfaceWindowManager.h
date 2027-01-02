#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"

class SurfaceWindow;

// ==============================================================================
// Application-level Surface window registry and input router.
//
// It owns no windows and performs no rendering. It maps an event's FWindowId to the
// Surface window and tracks the focused window. Per-window hit testing, target
// priority, pass-through/block/modal policy, focus, and capture are owned by
// FSurfaceViewportManager; Engine registers scene viewports as ordinary targets.
// ==============================================================================
class Surface_API FSurfaceWindowManager
{
public:
    void RegisterWindow(SurfaceWindow& Window);
    void UnregisterWindow(SurfaceWindow& Window);

    // Synthesizes the focus-loss transition before a window becomes unavailable
    // (for example, when minimized or destroyed). The per-window input target
    // retains its logical focus, but releases transient hover/capture state.
    void ClearWindowFocus(SurfaceWindow& Window);

    SurfaceWindow* FindWindow(FWindowId Id) const;
    SurfaceWindow* GetFocusedWindow() const;
    SurfaceWindow* GetPointerWindow() const;

    // The process-global cursor may only be changed by the window currently
    // receiving an input event while it owns the pointer.
    bool IsDispatchingPointerWindow() const
    {
        return DispatchingWindowId != InvalidWindowId
            && DispatchingWindowId == PointerWindowId;
    }

    const TArray<SurfaceWindow*>& GetWindows() const { return Windows; }

    // Routes an event within Surface. Returns true once Surface has taken ownership,
    // even when no content or viewport recipient chooses to handle it.
    bool RouteEvent(const FApplicationEvent& Event);

private:
    TArray<SurfaceWindow*> Windows;
    FWindowId FocusedWindowId = InvalidWindowId;
    FWindowId PointerWindowId = InvalidWindowId;
    FWindowId DispatchingWindowId = InvalidWindowId;
};
