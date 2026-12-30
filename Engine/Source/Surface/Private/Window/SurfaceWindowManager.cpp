#include "Window/SurfaceWindowManager.h"
#include "Core.h"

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
    if (Event.Type == EApplicationEventType::MouseButtonDown)
        TELOS_LOG(LogCore, Info,
            "[SurfaceWindowTrace] Click eventWindow={} windowFound={}",
            Event.WindowId, Window != nullptr);
    if (!Window)
        return true;

    if (Event.Type == EApplicationEventType::WindowFocusChanged)
    {
        if (Event.bFocused)
        {
            FocusedWindowId = Event.WindowId;
        }
        else
        {
            if (FocusedWindowId == Event.WindowId)
                FocusedWindowId = InvalidWindowId;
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

    FSurfaceViewportManager* Input = Window->GetViewportManager();
    if (Input)
    {
        const float PixelDensity = Event.PixelDensity > 0.0f ? Event.PixelDensity : 1.0f;
        const FIntPoint PointerPoint(
            static_cast<int32_t>(Event.MouseX * PixelDensity),
            static_cast<int32_t>(Event.MouseY * PixelDensity));
        Input->RouteSurfaceInput(Event, PointerPoint, Window->IsPointerCaptured());
        if (Window->IsPointerCaptured() && Input->ConsumePointerCaptureReleaseRequest())
            Window->SetPointerCapture(false);
    }

    // Escape releases native relative mode after the capture owner receives it.
    if (bReleaseCapture)
        Window->SetPointerCapture(false);

    return true;
}
