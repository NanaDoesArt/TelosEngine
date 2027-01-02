#include "Viewport/SurfaceViewportManager.h"

#include "Input/SurfaceInputRouter.h"
#include "Render/SurfaceCompositor.h"
#include "Viewport/SurfaceViewport.h"

FSurfaceViewportManager::FSurfaceViewportManager(
    FSurfaceCompositor& InCompositor,
    FSurfaceInputRouter& InInputRouter)
    : Compositor(InCompositor)
    , InputRouter(InInputRouter)
{
    CoordinateSpace.PhysicalSize = FIntPoint();
    CoordinateSpace.LogicalSize = FIntPoint();
}

FSurfaceViewportManager::~FSurfaceViewportManager()
{
    RemoveAllViewports();
}

void FSurfaceViewportManager::AddViewport(ISurfaceViewport& Viewport)
{
    if (ContainsViewport(&Viewport))
        return;

    const int32_t InsertIndex = FindInsertIndex(Viewport.GetSortOrder());
    Viewports.Emplace(nullptr);
    for (int32_t Index = Viewports.Num() - 1; Index > InsertIndex; --Index)
        Viewports[Index] = Viewports[Index - 1];
    Viewports[InsertIndex] = &Viewport;

    // Publish all memberships before notifying the viewport. Resize callbacks
    // may synchronously remove this viewport; removal must see it registered in
    // composition and input routing as well as in this manager.
    Compositor.AddLayer(&Viewport);
    InputRouter.AddInputTarget(Viewport);

    if (bHasCoordinateSpace)
        Viewport.OnSurfaceResized(CoordinateSpace);
}

bool FSurfaceViewportManager::RemoveViewport(ISurfaceViewport& Viewport)
{
    for (int32_t Index = 0; Index < Viewports.Num(); ++Index)
    {
        if (Viewports[Index] != &Viewport)
            continue;

        // Remove composition membership before routing callbacks. A focus/hover
        // callback may re-enter viewport teardown, so it must no longer find
        // this viewport registered.
        Viewports.RemoveAt(Index);
        Compositor.RemoveLayer(&Viewport);
        InputRouter.RemoveInputTarget(Viewport);
        return true;
    }
    return false;
}

void FSurfaceViewportManager::RemoveAllViewports()
{
    while (!Viewports.IsEmpty())
    {
        ISurfaceViewport* Viewport = Viewports[Viewports.Num() - 1];
        if (!Viewport)
        {
            Viewports.RemoveAt(Viewports.Num() - 1);
            continue;
        }
        RemoveViewport(*Viewport);
    }
}

bool FSurfaceViewportManager::ContainsViewport(const ISurfaceViewport* Viewport) const
{
    for (const ISurfaceViewport* Existing : Viewports)
        if (Existing == Viewport)
            return true;
    return false;
}

void FSurfaceViewportManager::ResizeViewports(
    const FSurfaceCoordinateSpace& InCoordinateSpace)
{
    CoordinateSpace = InCoordinateSpace;
    bHasCoordinateSpace = true;

    // Resize callbacks can add or remove viewports. Iterate a stable snapshot
    // and revalidate membership before dereferencing each non-owning pointer.
    const TArray<ISurfaceViewport*> ViewportSnapshot = Viewports;
    for (ISurfaceViewport* Viewport : ViewportSnapshot)
    {
        if (Viewport && ContainsViewport(Viewport) && Viewport->IsViewportValid())
            Viewport->OnSurfaceResized(CoordinateSpace);
    }
}

int32_t FSurfaceViewportManager::FindInsertIndex(int32_t SortOrder) const
{
    for (int32_t Index = 0; Index < Viewports.Num(); ++Index)
        if (SortOrder < Viewports[Index]->GetSortOrder())
            return Index;
    return Viewports.Num();
}
