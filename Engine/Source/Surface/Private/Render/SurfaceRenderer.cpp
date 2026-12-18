#include "Render/SurfaceRenderer.h"

#include "Core.h"
#include "RenderCore/RenderDevice.h"
#include "Render/SurfaceRenderTarget.h"
#include "RenderCore/Renderer.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Window/SurfaceWindow.h"

FSurfaceRenderer::FSurfaceRenderer(
    FRenderDevice* InDevice,
    IShaderProgramFactory* InShaderPrograms)
    : Device(InDevice)
    , ShaderPrograms(InShaderPrograms)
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

    if (!ShaderPrograms)
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] Cannot initialize the compositor without an engine shader-program provider.");
        return false;
    }

    return true;
}

void FSurfaceRenderer::Shutdown()
{
    // Both dependencies are borrowed. Engine controls their lifetime and keeps
    // them alive until Surface has released all windows and render targets.
    ShaderPrograms = nullptr;
    Device = nullptr;
}

bool FSurfaceRenderer::IsInitialized() const
{
    return Device != nullptr && Device->IsInitialized() && ShaderPrograms != nullptr;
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

    // One target-scoped frame owns the acquired swapchain image. The background
    // pass and scene viewport command lists all render to that image; presentation
    // occurs only after every layer has submitted its work.
    if (!Resource.BeginFrame())
        return;
    BackgroundPass->SetClearColor(Target->GetClearColor());
    BackgroundPass->Begin(Resource, Resource.GetRect());
    BackgroundPass->Clear();
    BackgroundPass->End();

    FRenderContext Context{
        Resource,
        Resource.GetRect(),
        *BackgroundPass,
        DeltaSeconds,
        ShaderPrograms
    };
    Renderer->Render(Context);
    if (!Resource.EndFrame())
    {
        TELOS_LOG(LogCore, Warning, "[Surface] Failed to complete and present the window frame.");
    }
}
