#include "Window/SurfaceWindow.h"

#include "Core.h"
#include "RenderCore/RenderGraphResources.h"
#include "SurfaceCore.h"

#include <cstdio>

class FSurfaceUIRenderLayer final : public ISurfaceRenderLayer
{
public:
    FSurfaceUIRenderLayer(FSurfaceCompositor& InCompositor, FUIManager& InUIManager,
        FWindowId WindowId, const FIntPoint& InLogicalSize, float DensityScale)
        : Compositor(&InCompositor), UIManager(&InUIManager), LogicalSize(InLogicalSize)
    {
        char ContextName[48]{};
        std::snprintf(ContextName, sizeof(ContextName), "SurfaceWindow_%u", WindowId);
        FUIContextDesc Desc;
        Desc.Name = ContextName;
        Desc.Size = LogicalSize;
        Desc.DensityScale = DensityScale;
        UIContext = UIManager->CreateContext(Desc);
        if (!UIContext)
        {
            TELOS_LOG(LogCore, Warning, "[Surface] Failed to create the UI context for window {}.", WindowId);
            return;
        }
        Compositor->AddLayer(this);
    }

    ~FSurfaceUIRenderLayer() override
    {
        if (Compositor)
            Compositor->RemoveLayer(this);
        if (UIManager && UIContext)
            UIManager->DestroyContext(*UIContext);
        UIContext = nullptr;
        Compositor = nullptr;
        UIManager = nullptr;
    }

    bool IsValid() const { return UIContext != nullptr; }
    IUIContext* GetContext() const { return UIContext; }
    const char* GetLayerName() const override { return "SurfaceUI"; }
    int32_t GetSortOrder() const override { return 10000; }
    void Render(FSurfaceRenderContext& Context) override { (void)Context; }

    bool AddToRenderGraph(FRDGBuilder& Graph, FSurfaceRenderContext& Context,
        FRDGTextureRef Output, bool bFinalLayer, bool bClearBeforeDraw) override
    {
        (void)bClearBeforeDraw;
        if (!UIContext || !Output || LogicalSize.X <= 0 || LogicalSize.Y <= 0)
            return false;

        const FIntRect PhysicalRect = Context.Target.GetRect();
        const FIntPoint ContextLogicalSize = LogicalSize;
        FRDGPassDesc PassDesc;
        PassDesc.Name = "SurfaceUI";
        PassDesc.Type = ERDGPassType::Graphics;
        FRDGTextureAccess& OutputAccess = PassDesc.Textures.Emplace();
        OutputAccess.Texture = Output;
        OutputAccess.Access = ERDGResourceAccess::ReadWrite;
        OutputAccess.State = ERHIResourceState::ShaderResource;
        PassDesc.Execute.BindLambda(
            [this, Output, PhysicalRect, ContextLogicalSize, bFinalLayer](FRDGPassContext& PassContext)
            {
                FRenderPass* Pass = PassContext.BeginRenderPass(Output, PhysicalRect, false);
                if (!Pass)
                    return false;
                const FUIRenderContext UIRenderContext{*Pass, ContextLogicalSize, PhysicalRect};
                if (!UIContext || !UIContext->Render(UIRenderContext))
                {
                    PassContext.AbortRenderPass();
                    return false;
                }
                return PassContext.EndRenderPass(bFinalLayer);
            });
        return Graph.AddPass(PassDesc);
    }

    void Resize(const FIntPoint& InLogicalSize, float DensityScale)
    {
        if (InLogicalSize.X <= 0 || InLogicalSize.Y <= 0)
            return;
        LogicalSize = InLogicalSize;
        if (UIContext)
            UIContext->Resize(LogicalSize, DensityScale);
    }
    bool ProcessInputEvent(const FApplicationEvent& Event)
    {
        return UIContext && UIContext->ProcessInputEvent(Event);
    }
    void Update()
    {
        if (UIContext)
            UIContext->Update();
    }

private:
    FSurfaceCompositor* Compositor = nullptr;
    FUIManager* UIManager = nullptr;
    IUIContext* UIContext = nullptr;
    FIntPoint LogicalSize;
};

SurfaceWindow::~SurfaceWindow()
{
    DestroyRenderObjects();
}

FRenderDevice* SurfaceWindow::GetRenderDevice() const
{
    return RenderTarget ? RenderTarget->GetResource().GetRenderDevice() : nullptr;
}

IUIContext* SurfaceWindow::GetUIContext() const
{
    return UILayer ? UILayer->GetContext() : nullptr;
}

bool SurfaceWindow::CreateRenderObjects(
    FRenderDevice& Device, uint32_t Width, uint32_t Height, FUIManager* UIManager)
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

    RenderTarget->SetClearColor(FLinearColor(0.055f, 0.065f, 0.085f, 1.0f));
    Compositor = TUniquePtr<FSurfaceCompositor>(new FSurfaceCompositor());
    ViewportManager = TUniquePtr<FSurfaceViewportManager>(new FSurfaceViewportManager(*Compositor));
    const FIntPoint GameSize = GetGameResolution();
    ViewportManager->SetCoordinateSpace(
        FIntPoint(static_cast<int32>(Width), static_cast<int32>(Height)), GameSize);
    ViewportManager->ResizeViewports(GameSize);

    if (UIManager && UIManager->IsInitialized())
    {
        UILayer = TUniquePtr<FSurfaceUIRenderLayer>(
            new FSurfaceUIRenderLayer(*Compositor, *UIManager, GetWindowId(), GetUIResolution(), ContentScale));
        if (!UILayer->IsValid())
            UILayer.Reset();
    }
    return true;
}

void SurfaceWindow::DestroyRenderObjects()
{
    UILayer.Reset();
    ViewportManager.Reset();
    Compositor.Reset();
    RenderTarget.Reset();
    InputHandler = nullptr;
}

bool SurfaceWindow::ResizeRenderObjects(uint32_t Width, uint32_t Height)
{
    if (!RenderTarget || !ViewportManager || !RenderTarget->Resize(Width, Height))
        return false;

    // Publish the drawable dimensions before resolving GameResolution. With a
    // zero override, the logical size follows the framebuffer and must not lag a resize.
    LastFramebufferWidth = static_cast<int32>(Width);
    LastFramebufferHeight = static_cast<int32>(Height);

    const FIntPoint GameSize = GetGameResolution();
    ViewportManager->SetCoordinateSpace(
        FIntPoint(static_cast<int32>(Width), static_cast<int32>(Height)), GameSize);
    ViewportManager->ResizeViewports(GameSize);
    if (UILayer)
        UILayer->Resize(GetUIResolution(), ContentScale);
    return true;
}

bool SurfaceWindow::ProcessUIInput(const FApplicationEvent& Event)
{
    if (!UILayer)
        return false;

    if (Event.Type == EApplicationEventType::WindowScaleChanged && Event.ContentScale > 0.0f)
    {
        ContentScale = Event.ContentScale;
        UILayer->Resize(GetUIResolution(), ContentScale);
    }

    FApplicationEvent UIEvent = Event;
    if (Event.IsMouse())
    {
        const FIntPoint LogicalSize = GetUIResolution();
        const int32 PhysicalWidth = LastFramebufferWidth > 0 ? LastFramebufferWidth : LogicalSize.X;
        const int32 PhysicalHeight = LastFramebufferHeight > 0 ? LastFramebufferHeight : LogicalSize.Y;
        const float Density = Event.PixelDensity > 0.0f ? Event.PixelDensity : 1.0f;
        if (PhysicalWidth > 0 && PhysicalHeight > 0)
        {
            const float ScaleX = static_cast<float>(LogicalSize.X) / PhysicalWidth;
            const float ScaleY = static_cast<float>(LogicalSize.Y) / PhysicalHeight;
            UIEvent.MouseX = Event.MouseX * Density * ScaleX;
            UIEvent.MouseY = Event.MouseY * Density * ScaleY;
            UIEvent.DeltaX = Event.DeltaX * Density * ScaleX;
            UIEvent.DeltaY = Event.DeltaY * Density * ScaleY;
        }
    }
    return UILayer->ProcessInputEvent(UIEvent);
}

void SurfaceWindow::UpdateUI()
{
    if (UILayer)
        UILayer->Update();
}
