#include "Render/SurfaceRenderer.h"

#include "Core.h"
#include "RHI/RHIDevice.h"
#include "Render/SurfaceRenderTarget.h"
#include "RenderCore/Renderer.h"
#include "RenderCore/RenderTargetResource.h"
#include "Window/SurfaceWindow.h"

FSurfaceRenderer::FSurfaceRenderer() = default;

FSurfaceRenderer::~FSurfaceRenderer()
{
    Shutdown();
}

bool FSurfaceRenderer::Initialize()
{
    return EnsureDevice();
}

void FSurfaceRenderer::Shutdown()
{
    Device.Reset();
}

bool FSurfaceRenderer::IsInitialized() const
{
    return Device.IsValid();
}

bool FSurfaceRenderer::EnsureDevice()
{
    if (Device.IsValid())
    {
        return true;
    }

    Device = CreateRHIDevice();
    if (!Device.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[Surface] No RHI device is available.");
        return false;
    }

    FRHIDeviceDesc Desc;
#if !defined(NDEBUG)
    Desc.bEnableDebug = true;
#endif
    Desc.bVSync = true;

    if (!Device->Initialize(Desc))
    {
        TELOS_LOG(LogCore, Error, "[Surface] RHI device initialization failed.");
        Device.Reset();
        return false;
    }

    return true;
}

bool FSurfaceRenderer::InitializeWindow(SurfaceWindow& Window, uint32_t Width, uint32_t Height)
{
    if (!EnsureDevice())
    {
        return false;
    }

    return Window.CreateRenderObjects(*Device, Width, Height);
}

void FSurfaceRenderer::ShutdownWindow(SurfaceWindow& Window)
{
    Window.DestroyRenderObjects();
}

void FSurfaceRenderer::BeginFrame()
{
    if (Device.IsValid())
    {
        Device->BeginFrame();
    }
}

void FSurfaceRenderer::RenderWindow(SurfaceWindow& Window, float DeltaSeconds)
{
    FSurfaceRenderTarget* Target = Window.GetRenderTarget();
    FRenderer* Renderer = Window.GetRenderer();

    if (!Device.IsValid() || !Target || !Target->IsValid() || !Renderer)
    {
        return;
    }

    FRenderTargetResource& Resource = Target->GetResource();
    FRenderPass* BackgroundPass = Resource.GetPrimaryPass();
    if (!BackgroundPass)
    {
        return;
    }

    // Paint the window background first. Surface viewports draw inside their own
    // passes afterwards, so a scene viewport can cover only its rectangle.
    BackgroundPass->Begin(Resource, Resource.GetRect());
    BackgroundPass->SetClearColor(Target->GetClearColor());
    BackgroundPass->Clear();
    BackgroundPass->End();

    FRenderContext Context{
        Resource,
        Resource.GetRect(),
        *BackgroundPass,
        DeltaSeconds
    };
    Renderer->Render(Context);
}

void FSurfaceRenderer::EndFrame()
{
    if (Device.IsValid())
    {
        Device->EndFrame();
    }
}
