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

    // Captured input belongs to the active handler; otherwise Surface content gets
    // first refusal and unhandled events continue to the handler.
    const bool bCapturedInput = Window->IsPointerCaptured()
        && (Event.IsMouse() || Event.IsKeyboard());
    const bool bContentConsumed = !bCapturedInput
        && Window->ProcessSurfaceInput(Event);

    // Focus transitions must reach the input recipient even if a content layer
    // reports them handled, so it can clear held input and capture requests.
    if (Handler && (!bContentConsumed
        || Event.Type == EApplicationEventType::WindowFocusChanged))
    {
        Handler->OnSurfaceInput(Event, *Window);
    }

    // Routing to a Surface window is terminal. An unhandled event simply has no
    // recipient; it is never forwarded to an Engine-level platform-event path.
    return true;
}
