#include "Render/SurfaceRenderer.h"

#include "Core.h"
#include "Modules/ModuleManager.h"
#include "RHI/RHIDevice.h"
#include "Render/SurfaceRenderTarget.h"
#include "RenderCore/Renderer.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Window/SurfaceWindow.h"

FSurfaceRenderer::FSurfaceRenderer(IRHIDevice* InDevice)
    : Device(InDevice)
{
}

FSurfaceRenderer::~FSurfaceRenderer()
{
    Shutdown();
}

bool FSurfaceRenderer::Initialize()
{
    // BGFX performs its native initialization lazily when the first window target is
    // created. At this point Engine has initialized/configured the RHI interface, but
    // IsInitialized() may remain false until InitializeWindow() creates that target.
    if (!Device)
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] Cannot initialize the compositor without an engine RHI device.");
        return false;
    }

    return true;
}

void FSurfaceRenderer::Shutdown()
{
    // The device is borrowed. Surface must release its windows/targets before Engine
    // shuts the device down, but it must never destroy the device itself.
    Device = nullptr;
}

bool FSurfaceRenderer::IsInitialized() const
{
    // Device existence means the engine has supplied a configured RHI instance.
    // Backend initialization may be deferred until the first window swap chain.
    return Device != nullptr;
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

void FSurfaceRenderer::BeginFrame()
{
    if (IsInitialized())
    {
        Device->BeginFrame();
    }
}

void FSurfaceRenderer::RenderWindow(SurfaceWindow& Window, float DeltaSeconds)
{
    FSurfaceRenderTarget* Target = Window.GetRenderTarget();
    FRenderer* Renderer = Window.GetRenderer();

    if (!IsInitialized() || !Target || !Target->IsValid() || !Renderer)
    {
        return;
    }

    FRenderTargetResource& Resource = Target->GetResource();
    FRenderPass* BackgroundPass = Resource.GetPrimaryPass();
    if (!BackgroundPass)
    {
        return;
    }

    // Surface is the top-level compositor: clear the window once, then let its
    // ordered layers contribute their contents within the target.
    BackgroundPass->Begin(Resource, Resource.GetRect());
    BackgroundPass->SetClearColor(Target->GetClearColor());
    BackgroundPass->Clear();
    BackgroundPass->End();

    const TArray<IShaderProgramFactory*> ShaderFactories =
        FModuleManager::Get().GetModularFeatures<IShaderProgramFactory>();
    IShaderProgramFactory* ShaderPrograms =
        ShaderFactories.Num() > 0 ? ShaderFactories[0] : nullptr;

    FRenderContext Context{
        Resource,
        Resource.GetRect(),
        *BackgroundPass,
        DeltaSeconds,
        ShaderPrograms
    };
    Renderer->Render(Context);
}

void FSurfaceRenderer::EndFrame()
{
    if (IsInitialized())
    {
        Device->EndFrame();
    }
}
