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
    if (!bSkipBackgroundClear && LayerCount == 0 && !BackgroundPass)
        return;

    // The first opaque fullscreen layer can replace the clear. Otherwise let
    // the first layer clear as part of its own render pass, avoiding a separate
    // clear-only queue submission. An empty compositor uses the primary pass
    // and finalizes presentation in that same submission.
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
        Context.bClearBeforeLayer = !bSkipBackgroundClear;
        Compositor->Render(Context);
    }

    // The final render pass may have performed the present transition and
    // signaled the window-frame fence as part of its own queue submission.
    const bool bFrameEnded = !Resource.IsFrameActive() || Resource.EndFrame();
    if (!bFrameEnded)
        TELOS_LOG(LogCore, Warning, "[Surface] Failed to complete and present the window frame.");
}
