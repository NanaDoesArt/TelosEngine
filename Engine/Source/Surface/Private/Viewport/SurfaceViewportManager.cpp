#include "Viewport/SurfaceViewportManager.h"

#include "Render/SurfaceCompositor.h"
#include "Viewport/SurfaceViewport.h"

FSurfaceViewportManager::FSurfaceViewportManager(FSurfaceCompositor& InCompositor)
    : Compositor(InCompositor)
{
}

FSurfaceViewportManager::~FSurfaceViewportManager()
{
    RemoveAllViewports();
}

void FSurfaceViewportManager::AddViewport(ISurfaceViewport& Viewport)
{
    if (ContainsViewport(&Viewport))
    {
        return;
    }

    const int32_t InsertIndex = FindInsertIndex(Viewport.GetSortOrder());
    Viewports.Emplace(nullptr);
    for (int32_t Index = Viewports.Num() - 1; Index > InsertIndex; --Index)
    {
        Viewports[Index] = Viewports[Index - 1];
    }
    Viewports[InsertIndex] = &Viewport;

    if (LogicalSize.X > 0 && LogicalSize.Y > 0)
        Viewport.OnSurfaceResized(LogicalSize);

    Compositor.AddLayer(&Viewport);
}

bool FSurfaceViewportManager::RemoveViewport(ISurfaceViewport& Viewport)
{
    for (int32_t Index = 0; Index < Viewports.Num(); ++Index)
    {
        if (Viewports[Index] != &Viewport)
        {
            continue;
        }

        Compositor.RemoveLayer(&Viewport);
        if (FocusedViewport == &Viewport)
        {
            FocusedViewport->OnSurfaceFocusChanged(false);
            FocusedViewport = nullptr;
        }
        Viewports.RemoveAt(Index);
        return true;
    }

    return false;
}

void FSurfaceViewportManager::RemoveAllViewports()
{
    for (ISurfaceViewport* Viewport : Viewports)
    {
        if (Viewport)
        {
            if (FocusedViewport == Viewport)
            {
                FocusedViewport->OnSurfaceFocusChanged(false);
                FocusedViewport = nullptr;
            }
            Compositor.RemoveLayer(Viewport);
        }
    }

    Viewports.Empty();
    FocusedViewport = nullptr;
}

bool FSurfaceViewportManager::ContainsViewport(const ISurfaceViewport* Viewport) const
{
    for (const ISurfaceViewport* Existing : Viewports)
    {
        if (Existing == Viewport)
        {
            return true;
        }
    }

    return false;
}

ISurfaceViewport* FSurfaceViewportManager::FindViewportAt(const FIntPoint& SurfacePoint) const
{
    FIntPoint Point = SurfacePoint;
    if (PhysicalSize.X > 0 && PhysicalSize.Y > 0 && LogicalSize.X > 0 && LogicalSize.Y > 0)
    {
        Point.X = Point.X * LogicalSize.X / PhysicalSize.X;
        Point.Y = Point.Y * LogicalSize.Y / PhysicalSize.Y;
    }
    // Later entries sit above earlier ones, so hit-test from the top down.
    for (int32_t Index = Viewports.Num() - 1; Index >= 0; --Index)
    {
        ISurfaceViewport* Viewport = Viewports[Index];
        if (Viewport && Viewport->IsViewportValid() && Viewport->GetViewportRect().Contains(Point)
        {
            return Viewport;
        }
    }

    return nullptr;
}

void FSurfaceViewportManager::ClearInputFocus()
{
    if (FocusedViewport)
        FocusedViewport->OnSurfaceFocusChanged(false);
    FocusedViewport = nullptr;
}

bool FSurfaceViewportManager::RouteSurfaceInput(
    const FApplicationEvent& Event,
    const FIntPoint& SurfacePoint,
    bool bPointerCaptured)
{
    if (Event.Type == EApplicationEventType::WindowFocusChanged && !Event.bFocused)
    {
        if (FocusedViewport)
        {
            FocusedViewport->OnSurfaceInput(Event, FIntPoint());
            FocusedViewport->OnSurfaceFocusChanged(false);
        }
        FocusedViewport = nullptr;
        return true;
    }

    const bool bKeyboardEvent = Event.IsKeyboard()
        || Event.Type == EApplicationEventType::TextInput
        || Event.Type == EApplicationEventType::TextEditing;

    ISurfaceViewport* Target = nullptr;
    FIntPoint Point = SurfacePoint;
    if (PhysicalSize.X > 0 && PhysicalSize.Y > 0 && LogicalSize.X > 0 && LogicalSize.Y > 0)
    {
        Point.X = Point.X * LogicalSize.X / PhysicalSize.X;
        Point.Y = Point.Y * LogicalSize.Y / PhysicalSize.Y;
    }

    if (bKeyboardEvent)
    {
        Target = FocusedViewport;
    }
    else if (Event.IsMouse())
    {
        Target = bPointerCaptured ? FocusedViewport : FindViewportAt(SurfacePoint);
        if (Event.Type == EApplicationEventType::MouseButtonDown && FocusedViewport != Target)
        {
            if (FocusedViewport)
                FocusedViewport->OnSurfaceFocusChanged(false);
            FocusedViewport = Target;
            if (FocusedViewport)
                FocusedViewport->OnSurfaceFocusChanged(true);
        }
    }
    else
    {
        return false;
    }

    if (!Target || !Target->IsViewportValid())
        return false;

    const FIntRect Rect = Target->GetViewportRect();
    const FIntPoint LocalPoint(Point.X - Rect.Min.X, Point.Y - Rect.Min.Y);
    return Target->OnSurfaceInput(Event, LocalPoint);
}

void FSurfaceViewportManager::SetCoordinateSpace(
    const FIntPoint& InPhysicalSize,
    const FIntPoint& InLogicalSize)
{
    PhysicalSize = InPhysicalSize;
    LogicalSize = InLogicalSize;
}

void FSurfaceViewportManager::ResizeViewports(const FIntPoint& NewSurfaceSize)
{
    for (ISurfaceViewport* Viewport : Viewports)
    {
        if (Viewport)
        {
            Viewport->OnSurfaceResized(NewSurfaceSize);
        }
    }
}

int32_t FSurfaceViewportManager::FindInsertIndex(int32_t SortOrder) const
{
    for (int32_t Index = 0; Index < Viewports.Num(); ++Index)
    {
        if (SortOrder < Viewports[Index]->GetSortOrder())
        {
            return Index;
        }
    }

    return Viewports.Num();
}
