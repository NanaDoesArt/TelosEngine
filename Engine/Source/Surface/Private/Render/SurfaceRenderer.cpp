#include "Render/SurfaceRenderer.h"

#include "Core.h"
#include "RHI/RHIDevice.h"
#include "Render/SurfaceRenderTarget.h"
#include "RenderCore/Renderer.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Window/SurfaceWindow.h"

FSurfaceRenderer::FSurfaceRenderer(
    IRHIDevice* InDevice,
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
            "[Surface] Cannot initialize the compositor without an engine RHI device.");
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
    return Device != nullptr && ShaderPrograms != nullptr;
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
