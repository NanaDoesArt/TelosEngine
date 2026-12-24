#include "Render/SurfaceRenderer.h"

#include "Core.h"
#include "Async/ThreadContext.h"
#include "RenderCore/RenderDevice.h"
#include "Render/SurfaceRenderTarget.h"
#include "RenderCore/RenderTargetResource.h"
#include "Window/SurfaceWindow.h"

#include <chrono>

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
    FRenderPass* BackgroundPass = Resource.GetPrimaryPass();
    if (!bSkipBackgroundClear && !BackgroundPass)
        return;

    // Sample the surface/present path independently from SceneRenderer so
    // long swap-chain waits can be distinguished from compositor command work.
    const bool bCapturePerformance = (++PerformanceDiagnosticFrame % 120u) == 1u;
    using FPerformanceClock = std::chrono::steady_clock;
    const auto FrameStart = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};

    // The first opaque fullscreen layer can replace the separate background
    // pass. Otherwise retain the clear so partial/transparent layers have a
    // well-defined destination.
    const auto BeginFrameStart = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};
    const bool bBeganFrame = Resource.BeginFrame();
    const auto BeginFrameEnd = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};
    if (!bBeganFrame)
        return;

    const auto BackgroundStart = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};
    if (!bSkipBackgroundClear)
    {
        BackgroundPass->SetClearColor(Target->GetClearColor());
        BackgroundPass->Begin(Resource, Resource.GetRect());
        BackgroundPass->Clear();
        BackgroundPass->End();
    }
    const auto BackgroundEnd = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};

    const auto CompositorStart = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};
    Compositor->Render(Context);
    const auto CompositorEnd = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};

    // The final render pass may have performed the present transition and
    // signaled the window-frame fence as part of its own queue submission.
    const auto PresentStart = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};
    const bool bFrameEnded = !Resource.IsFrameActive() || Resource.EndFrame();
    const auto PresentEnd = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};
    if (!bFrameEnded)
        TELOS_LOG(LogCore, Warning, "[Surface] Failed to complete and present the window frame.");

    if (bCapturePerformance)
    {
        const auto ToMilliseconds = [](const FPerformanceClock::time_point& Start,
                                       const FPerformanceClock::time_point& End)
        {
            return std::chrono::duration<double, std::milli>(End - Start).count();
        };
        TELOS_LOG(LogCore, Info,
            "[Surface/Perf] beginFrameMs={} backgroundMs={} compositorMs={} presentMs={} totalMs={}",
            ToMilliseconds(BeginFrameStart, BeginFrameEnd),
            ToMilliseconds(BackgroundStart, BackgroundEnd),
            ToMilliseconds(CompositorStart, CompositorEnd),
            ToMilliseconds(PresentStart, PresentEnd),
            ToMilliseconds(FrameStart, PresentEnd));
    }
}
