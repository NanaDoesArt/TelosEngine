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

    // Surface content is the normal first recipient. Once a viewport has captured
    // the pointer, however, its routed input context owns mouse and keyboard events
    // until capture is released (including Escape); UI must not steal that stream.
    const bool bCapturedInput = Window->IsPointerCaptured()
        && (Event.IsMouse() || Event.IsKeyboard());
    const bool bContentConsumed = !bCapturedInput
        && Window->ProcessSurfaceInput(Event);

    // Focus transitions must reach the input recipient even if a content layer
    // reports them handled, so it can clear gameplay state and capture requests.
    ISurfaceInputHandler* Handler = Window->GetInputHandler();
    if (Handler && (!bContentConsumed
        || Event.Type == EApplicationEventType::WindowFocusChanged))
    {
        Handler->OnSurfaceInput(Event, *Window);
    }

    // Routing to a Surface window is terminal. An unhandled event simply has no
    // recipient; it is never forwarded to an Engine-level platform-event path.
    return true;
}
