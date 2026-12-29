#include "Window/SurfaceWindowManager.h"

#include "Input/SurfaceInputHandler.h"
#include "Window/SurfaceWindow.h"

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

        if (FocusedWindowId == Window.GetWindowId())
        {
            FocusedWindowId = InvalidWindowId;
        }

        Windows.RemoveAt(Index);
        return;
    }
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

bool FSurfaceWindowManager::RouteEvent(const FApplicationEvent& Event)
{
    SurfaceWindow* Window = FindWindow(Event.WindowId);
    // Events without a registered window (for example process-level events) are
    // still owned by Surface; there is no downstream Engine input queue.
    if (!Window)
        return true;

    if (Event.Type == EApplicationEventType::WindowFocusChanged)
    {
        if (Event.bFocused)
        {
            FocusedWindowId = Event.WindowId;
        }
        else if (FocusedWindowId == Event.WindowId)
        {
            FocusedWindowId = InvalidWindowId;
            Window->SetPointerCapture(false);
        }
    }

    const EKey RoutedKey = Event.PhysicalKey != EKey::Unknown
        ? Event.PhysicalKey : Event.Key;
    const bool bReleaseCapture = Window->IsPointerCaptured()
        && Event.Type == EApplicationEventType::KeyDown
        && RoutedKey == EKey::Escape;

    const bool bKeyboardEvent = Event.IsKeyboard()
        || Event.Type == EApplicationEventType::TextInput
        || Event.Type == EApplicationEventType::TextEditing;
    const bool bCapturedInput = Window->IsPointerCaptured()
        && (Event.IsMouse() || bKeyboardEvent);

    // UI dispatch updates its hit/focus state before Surface chooses a scene
    // viewport. Captured input bypasses UI and remains exclusive to the focused
    // viewport until capture is released.
    const bool bHasUiKeyboardFocus = Window->HasSurfaceKeyboardFocus();
    const bool bContentProcessed = !bCapturedInput
        && Window->ProcessSurfaceInput(Event);
    const bool bPointerOverContent = Event.IsMouse()
        && Window->IsPointerOverContent();
    const bool bContentOwnsEvent = !bCapturedInput
        && (bContentProcessed
            || (bKeyboardEvent && bHasUiKeyboardFocus)
            || bPointerOverContent);

    FSurfaceViewportManager* Viewports = Window->GetViewportManager();
    if (Viewports && bContentOwnsEvent
        && (Event.Type == EApplicationEventType::MouseButtonDown
            || (bKeyboardEvent && bHasUiKeyboardFocus)))
    {
        Viewports->ClearInputFocus();
    }
    const FIntPoint PointerPoint(
        static_cast<int32_t>(Event.MouseX),
        static_cast<int32_t>(Event.MouseY));

    // Focus loss is always delivered to the currently focused target so it can
    // clear held input, even when the content context also observes the event.
    if (Viewports && (Event.Type == EApplicationEventType::WindowFocusChanged
        || !bContentOwnsEvent || bCapturedInput))
    {
        Viewports->RouteSurfaceInput(Event, PointerPoint, bCapturedInput);
    }

    // Escape is a Surface-level cancellation of native relative mode. The focused
    // target receives the key first, then capture is released.
    if (bReleaseCapture)
        Window->SetPointerCapture(false);

    // Routing to a Surface window is terminal. An unhandled event simply has no
    // recipient; it is never forwarded to an Engine-level platform-event path.
    return true;
}
