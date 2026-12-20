#include "Window/SurfaceWindow.h"

#include "Core.h"


// SurfaceWindow is currently a declarative root widget plus a non-owning attachment to the
// Application module's FWindow. Window creation and destruction are coordinated by
// FSurfaceApplication so that native lifetime cannot outlive the backend.
//
// The window owns its Surface render target (the swap chain) and the per-window viewport
// manager. It does not own scene viewports or game-thread render-target interfaces; those
// live one layer up in Engine.

SurfaceWindow::~SurfaceWindow()
{
    DestroyRenderObjects();
}

FRenderDevice* SurfaceWindow::GetRenderDevice() const
{
    return RenderTarget ? RenderTarget->GetResource().GetRenderDevice() : nullptr;
}

bool SurfaceWindow::CreateRenderObjects(FRenderDevice& Device, uint32_t Width, uint32_t Height)
{
    DestroyRenderObjects();

    if (Width == 0 || Height == 0 || !GetNativeWindowHandle().IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] Cannot create render objects for a window without a valid native handle and size.");
        return false;
    }

    FSurfaceRenderTargetDesc Desc;
    Desc.Width = Width;
    Desc.Height = Height;
    Desc.ColorFormat = EPixelFormat::BGRA8;
    Desc.DepthFormat = EPixelFormat::D24S8;
    Desc.bWindow = true;
    Desc.bVSync = Definition.bVSync;
    Desc.Window = GetNativeWindowHandle();

    RenderTarget = TUniquePtr<FSurfaceRenderTarget>(new FSurfaceRenderTarget());
    if (!RenderTarget->Create(Device, Desc))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create the window render target.");
        RenderTarget.Reset();
        return false;
    }

    // A dedicated dark background for the composition. Scene viewports draw over this
    // clear color instead of replacing it.
    RenderTarget->SetClearColor(FLinearColor(0.055f, 0.065f, 0.085f, 1.0f));

    Compositor = TUniquePtr<FSurfaceCompositor>(new FSurfaceCompositor());
    ViewportManager = TUniquePtr<FSurfaceViewportManager>(new FSurfaceViewportManager(*Compositor));
    const FIntPoint GameSize = GetGameResolution();
    ViewportManager->SetCoordinateSpace(
        FIntPoint(static_cast<int32>(Width), static_cast<int32>(Height)), GameSize);
    ViewportManager->ResizeViewports(GameSize);
    return true;
}

void SurfaceWindow::DestroyRenderObjects()
{
    ViewportManager.Reset();
    Compositor.Reset();
    RenderTarget.Reset();
    InputHandler = nullptr;
}

bool SurfaceWindow::ResizeRenderObjects(uint32_t Width, uint32_t Height)
{
    if (!RenderTarget || !ViewportManager)
    {
        return false;
    }

    if (!RenderTarget->Resize(Width, Height))
    {
        return false;
    }

    const FIntPoint GameSize = GetGameResolution();
    ViewportManager->SetCoordinateSpace(
        FIntPoint(static_cast<int32_t>(Width), static_cast<int32_t>(Height)), GameSize);
    ViewportManager->ResizeViewports(GameSize);
    return true;
}
