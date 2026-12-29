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

    ISurfaceInputHandler* Handler = Window->GetInputHandler();
    const EKey RoutedKey = Event.PhysicalKey != EKey::Unknown
        ? Event.PhysicalKey : Event.Key;
    const bool bReleaseCapture = Window->IsPointerCaptured()
        && Event.Type == EApplicationEventType::KeyDown
        && RoutedKey == EKey::Escape;

    // Escape cancels relative mouse capture. Deliver it to the active input handler
    // first so gameplay can clear its capture intent and held-key state; UI must not
    // swallow the cancellation key while the pointer is captured.
    if (bReleaseCapture)
    {
        if (Handler)
            Handler->OnSurfaceInput(Event, *Window);
        Window->SetPointerCapture(false);
        return true;
    }

    const bool bKeyboardEvent = Event.IsKeyboard()
        || Event.Type == EApplicationEventType::TextInput
        || Event.Type == EApplicationEventType::TextEditing;

    // Pointer capture is exclusive: the captured target owns the complete
    // pointer/keyboard/text stream until it releases capture or the window loses focus.
    const bool bCapturedInput = Window->IsPointerCaptured()
        && (Event.IsMouse() || bKeyboardEvent);

    // UI hit testing and UI event dispatch happen together in SurfaceCore. The
    // context updates its hover target before dispatching button/wheel events;
    // use that hit result even when the hovered element has no event listener.
    // This prevents the underlying scene viewport from receiving clicks through
    // visually interactive UI while still allowing clicks outside UI to reach it.
    const bool bHasUiKeyboardFocus = Window->HasSurfaceKeyboardFocus();
    const bool bContentProcessed = !bCapturedInput
        && Window->ProcessSurfaceInput(Event);
    const bool bPointerOverContent = Event.IsMouse()
        && Window->IsPointerOverContent();
    const bool bContentOwnsEvent = !bCapturedInput
        && (bContentProcessed
            || (bKeyboardEvent && bHasUiKeyboardFocus)
            || bPointerOverContent);

    // Focus transitions always reach the active Engine target so it can clear
    // held input. All other events fall through only when SurfaceCore does not
    // own them and no native pointer capture is active.
    if (Handler && (!bContentOwnsEvent || bCapturedInput
        || Event.Type == EApplicationEventType::WindowFocusChanged))
    {
        Handler->OnSurfaceInput(Event, *Window);
    }

    // Routing to a Surface window is terminal. An unhandled event simply has no
    // recipient; it is never forwarded to an Engine-level platform-event path.
    return true;
}
