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

bool FSurfaceRenderer::InitializeWindow(SurfaceWindow& Window, uint32_t Width, uint32_t Height, FUIManager* UIManager)
{
    if (!IsInitialized())
    {
        return false;
    }

    return Window.CreateRenderObjects(*Device, Width, Height, UIManager);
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
    Context.BackgroundColor = Target->GetClearColor();

    const bool bBeganFrame = Resource.BeginFrame();
    if (!bBeganFrame)
        return;

    // Surface builds the ordered layer sequence in one RDG. Its final pass
    // presents; EndFrame remains the failure fallback.
    Compositor->Render(Context);
    const bool bFrameEnded = !Resource.IsFrameActive() || Resource.EndFrame();
    if (!bFrameEnded)
        TELOS_LOG(LogCore, Warning, "[Surface] Failed to complete and present the window frame.");
}
