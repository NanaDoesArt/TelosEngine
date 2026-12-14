#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"

class SurfaceWindow;

// ==============================================================================
// Application-level Surface window registry and input router.
//
// It owns no windows and performs no rendering. It maps an event's FWindowId to the
// Surface window, tracks the focused window, and hands the event to that window's
// input handler. Per-window viewport hit-testing belongs to FSurfaceViewportManager;
// scene-specific policy belongs to FSceneViewportManager.
// ==============================================================================
class Surface_API FSurfaceWindowManager
{
public:
    void RegisterWindow(SurfaceWindow& Window);
    void UnregisterWindow(SurfaceWindow& Window);

    SurfaceWindow* FindWindow(FWindowId Id) const;
    SurfaceWindow* GetFocusedWindow() const;

    const TArray<SurfaceWindow*>& GetWindows() const { return Windows; }

    // Returns true when a window handler consumed the event.
    bool RouteEvent(const FApplicationEvent& Event);

private:
    TArray<SurfaceWindow*> Windows;
    FWindowId FocusedWindowId = InvalidWindowId;
};
