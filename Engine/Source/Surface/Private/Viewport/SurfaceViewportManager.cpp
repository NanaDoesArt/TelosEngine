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

    Compositor.AddLayer(&Viewport);
    InputRouter.AddInputTarget(Viewport);
}

bool FSurfaceViewportManager::RemoveViewport(ISurfaceViewport& Viewport)
{
    for (int32_t Index = 0; Index < Viewports.Num(); ++Index)
    {
        if (Viewports[Index] != &Viewport)
            continue;

        // Remove routing before composition membership so focus/hover callbacks
        // cannot observe a viewport that is already being torn down.
        InputRouter.RemoveInputTarget(Viewport);
        Compositor.RemoveLayer(&Viewport);
        Viewports.RemoveAt(Index);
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

void FSurfaceViewportManager::ResizeViewports(const FIntPoint& NewSurfaceSize)
{
    for (ISurfaceViewport* Viewport : Viewports)
        if (Viewport)
            Viewport->OnSurfaceResized(NewSurfaceSize);
}

int32_t FSurfaceViewportManager::FindInsertIndex(int32_t SortOrder) const
{
    for (int32_t Index = 0; Index < Viewports.Num(); ++Index)
        if (SortOrder < Viewports[Index]->GetSortOrder())
            return Index;
    return Viewports.Num();
}
