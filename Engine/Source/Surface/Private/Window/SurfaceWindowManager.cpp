#include "Window/SurfaceWindowManager.h"

#include "Window/SurfaceWindow.h"
#include "Input/SurfaceInputRouter.h"
#include "Math/Vector2D.h"

namespace
{
    class FScopedWindowInputDispatch
    {
    public:
        FScopedWindowInputDispatch(FWindowId& ActiveWindowId, FWindowId NewWindowId)
            : ActiveWindowId(ActiveWindowId)
            , PreviousWindowId(ActiveWindowId)
        {
            this->ActiveWindowId = NewWindowId;
        }

        ~FScopedWindowInputDispatch()
        {
            ActiveWindowId = PreviousWindowId;
        }

    private:
        FWindowId& ActiveWindowId;
        FWindowId PreviousWindowId;
    };
}

void FSurfaceWindowManager::RegisterWindow(SurfaceWindow& Window)
{
    for (SurfaceWindow* Existing : Windows)
    {
        if (Existing == &Window)
        {
            return;
        }
    }

    Windows.Add(&Window);
}

void FSurfaceWindowManager::UnregisterWindow(SurfaceWindow& Window)
{
    for (int32_t Index = 0; Index < Windows.Num(); ++Index)
    {
        if (Windows[Index] != &Window)
        {
            continue;
        }

        ClearWindowFocus(Window);
        Windows.RemoveAt(Index);
        return;
    }
}

void FSurfaceWindowManager::ClearWindowFocus(SurfaceWindow& Window)
{
    if (FindWindow(Window.GetWindowId()) != &Window)
        return;

    FApplicationEvent Event;
    Event.Type = EApplicationEventType::WindowFocusChanged;
    Event.WindowId = Window.GetWindowId();
    Event.bFocused = false;
    RouteEvent(Event);
}

SurfaceWindow* FSurfaceWindowManager::FindWindow(FWindowId Id) const
{
    if (Id == InvalidWindowId)
    {
        return nullptr;
    }

    for (SurfaceWindow* Window : Windows)
    {
        if (Window && Window->GetWindowId() == Id)
        {
            return Window;
        }
    }

    return nullptr;
}

SurfaceWindow* FSurfaceWindowManager::GetFocusedWindow() const
{
    return FindWindow(FocusedWindowId);
}

SurfaceWindow* FSurfaceWindowManager::GetPointerWindow() const
{
    return FindWindow(PointerWindowId);
}

bool FSurfaceWindowManager::RouteEvent(const FApplicationEvent& Event)
{
    SurfaceWindow* Window = FindWindow(Event.WindowId);
    if (!Window)
        return true;

    const bool bPointerLeftWindow = Event.Type == EApplicationEventType::MouseLeft;
    // The OS cursor is still mouse-owned. Pen/touch contacts must not steal
    // the process-global cursor owner from the actual mouse pointer.
    if (Event.IsMouse() && !bPointerLeftWindow)
        PointerWindowId = Event.WindowId;

    // Focus transitions may recursively route an event for another window.
    // Restore the previous owner when nested dispatch returns.
    FScopedWindowInputDispatch DispatchScope(DispatchingWindowId, Event.WindowId);

    if (Event.Type == EApplicationEventType::WindowFocusChanged)
    {
        if (Event.bFocused)
        {
            // Some window managers deliver focus-gained without a matching
            // focus-lost event for the previous window. Enforce one active
            // Surface focus owner and synthesize the missing transition.
            if (FocusedWindowId != InvalidWindowId
                && FocusedWindowId != Event.WindowId)
            {
                SurfaceWindow* PreviousWindow = FindWindow(FocusedWindowId);
                if (PreviousWindow)
                    ClearWindowFocus(*PreviousWindow);
                else
                    FocusedWindowId = InvalidWindowId;
            }

            FocusedWindowId = Event.WindowId;
        }
        else
        {
            // Keep the old window as the active routing context until the input
            // target receives focus loss. RmlUi may reset the global cursor while
            // processing that event; clear the ids after dispatch below.
            Window->SetPointerCapture(false);
        }
    }

    // Scale changes update the content context but are not input-target events.
    if (Event.Type == EApplicationEventType::WindowScaleChanged)
        Window->ProcessSurfaceInput(Event);

    const EKey RoutedKey = Event.PhysicalKey != EKey::Unknown
        ? Event.PhysicalKey : Event.Key;
    const bool bReleaseCapture = Window->IsPointerCaptured()
        && Event.Type == EApplicationEventType::KeyDown
        && RoutedKey == EKey::Escape;

    FSurfaceInputRouter* Input = Window->GetInputRouter();
    if (Input)
    {
        const float PixelDensity = Event.PixelDensity > 0.0f ? Event.PixelDensity : 1.0f;
        const float PointerX = Event.IsNonMousePointer()
            ? Event.PointerX : Event.MouseX;
        const float PointerY = Event.IsNonMousePointer()
            ? Event.PointerY : Event.MouseY;
        const FVector2f PointerPoint(
            PointerX * PixelDensity,
            PointerY * PixelDensity);
        Input->RouteSurfaceInput(Event, PointerPoint, Window->IsPointerCaptured());
        if (Window->IsPointerCaptured() && Input->ConsumePointerCaptureReleaseRequest())
            Window->SetPointerCapture(false);
    }

    // Escape releases native relative mode after the capture owner receives it.
    if (bReleaseCapture)
        Window->SetPointerCapture(false);

    if (Event.Type == EApplicationEventType::WindowFocusChanged && !Event.bFocused)
    {
        if (FocusedWindowId == Event.WindowId)
            FocusedWindowId = InvalidWindowId;
        if (PointerWindowId == Event.WindowId)
            PointerWindowId = InvalidWindowId;
    }

    if (bPointerLeftWindow && PointerWindowId == Event.WindowId)
        PointerWindowId = InvalidWindowId;

    return true;
}
