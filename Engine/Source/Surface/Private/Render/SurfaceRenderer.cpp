#include "Render/SurfaceRenderer.h"

#include "Core.h"
#include "Async/ThreadContext.h"
#include "RenderCore/RenderDevice.h"
#include "Render/SurfaceRenderTarget.h"
#include "RenderCore/RenderTargetResource.h"
#include "Window/SurfaceWindow.h"


FSurfaceRenderer::FSurfaceRenderer(FRenderDevice* InDevice)
    : Device(InDevice)
{
}

FSurfaceRenderer::~FSurfaceRenderer()
{
    Shutdown();
}

bool FSurfaceRenderer::Initialize()
{
    if (!Device)
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] Cannot initialize the compositor without an engine RenderCore device.");
        return false;
    }

    return true;
}

void FSurfaceRenderer::Shutdown()
{
    // The device is borrowed. Engine keeps it alive until Surface has released
    // all windows and render targets.
    Device = nullptr;
}

bool FSurfaceRenderer::IsInitialized() const
{
    return Device != nullptr && Device->IsInitialized();
}

bool FSurfaceRenderer::InitializeWindow(SurfaceWindow& Window, uint32_t Width, uint32_t Height)
{
    if (!IsInitialized())
    {
        return false;
    }

    return Window.CreateRenderObjects(*Device, Width, Height);
}

void FSurfaceRenderer::ShutdownWindow(SurfaceWindow& Window)
{
    Window.DestroyRenderObjects();
}

void FSurfaceRenderer::RenderWindow(SurfaceWindow& Window, float DeltaSeconds)
{
    FThreadContext::CheckRenderThread("FSurfaceRenderer::RenderWindow");
    FSurfaceRenderTarget* Target = Window.GetRenderTarget();
    FSurfaceCompositor* Compositor = Window.GetCompositor();

    if (!IsInitialized() || !Target || !Target->IsValid() || !Compositor)
    {
        return;
    }

    FRenderTargetResource& Resource = Target->GetResource();
    FSurfaceRenderContext Context{ Resource, DeltaSeconds, Window.GetGameResolution() };
    const bool bSkipBackgroundClear = Compositor->HasOpaqueFullscreenBase(Context);
    const int32_t LayerCount = Compositor->GetNumLayers();
    FRenderPass* BackgroundPass = Resource.GetPrimaryPass();
    if (!bSkipBackgroundClear && !BackgroundPass)
        return;

    // A fullscreen opaque base needs no clear. With layers that do not cover
    // the whole target, keep the full-target clear pass; a partial layer's
    // render area cannot correctly clear pixels outside its own viewport.
    // With no layers, combine clear and presentation in one full-target pass.
    const bool bBeganFrame = Resource.BeginFrame();
    if (!bBeganFrame)
        return;

    if (!bSkipBackgroundClear && LayerCount == 0)
    {
        BackgroundPass->SetClearColor(Target->GetClearColor());
        if (BackgroundPass->Begin(Resource, Resource.GetRect(), true))
            BackgroundPass->End(true);
    }
    else
    {
        if (!bSkipBackgroundClear)
        {
            BackgroundPass->SetClearColor(Target->GetClearColor());
            if (BackgroundPass->Begin(Resource, Resource.GetRect(), true))
                BackgroundPass->End();
        }

        Compositor->Render(Context);
    }

    // The final render pass may have performed the present transition and
    // signaled the window-frame fence as part of its own queue submission.
    const bool bFrameEnded = !Resource.IsFrameActive() || Resource.EndFrame();
    if (!bFrameEnded)
        TELOS_LOG(LogCore, Warning, "[Surface] Failed to complete and present the window frame.");
}
