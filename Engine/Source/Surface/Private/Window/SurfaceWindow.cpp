#include "Window/SurfaceWindow.h"

#include "Core.h"
#include "RenderCore/RenderGraphResources.h"
#include "SurfaceCore.h"

#include <cstdio>
#include <functional>

class FSurfaceContentLayer final : public ISurfaceRenderLayer, public ISurfaceInputTarget
{
public:
    FSurfaceContentLayer(
        FSurfaceCompositor& InCompositor,
        FSurfaceRuntime& InRuntime,
        ISurfaceRenderer& InRenderer,
        FWindowId WindowId,
        const FIntPoint& InLogicalSize,
        const FIntPoint& InInputSize,
        float DensityScale,
        std::function<bool(const FApplicationEvent&)> InInputCallback)
        : Compositor(&InCompositor), Runtime(&InRuntime), Renderer(&InRenderer),
          LogicalSize(InLogicalSize), InputSize(InInputSize), InputCallback(eastl::move(InInputCallback))
    {
        char ContextName[48]{};
        std::snprintf(ContextName, sizeof(ContextName), "SurfaceWindow_%u", WindowId);
        FSurfaceContextDesc Desc;
        Desc.Name = ContextName;
        Desc.Size = LogicalSize;
        Desc.DensityScale = DensityScale;
        SurfaceContext = Runtime->CreateContext(Desc);
        if (!SurfaceContext)
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Failed to create the content context for window {} (logical size {}x{}).",
                WindowId, LogicalSize.X, LogicalSize.Y);
            return;
        }
        Compositor->AddLayer(this);
    }

    ~FSurfaceContentLayer() override
    {
        if (Compositor)
            Compositor->RemoveLayer(this);
        if (Runtime && SurfaceContext)
            Runtime->DestroyContext(*SurfaceContext);
        SurfaceContext = nullptr;
        Runtime = nullptr;
        Renderer = nullptr;
        Compositor = nullptr;
    }

    bool IsValid() const { return SurfaceContext != nullptr; }
    void SetInputSize(const FIntPoint& Size) { InputSize = Size; }
    bool IsInputTargetValid() const override { return IsValid(); }
    FIntRect GetInputRect() const override { return FIntRect(0, 0, InputSize.X, InputSize.Y); }
    int32_t GetInputPriority() const override { return 10000; }
    bool HasInputKeyboardFocus() const override
    {
        return SurfaceContext && SurfaceContext->HasKeyboardFocus();
    }
    ESurfaceInputPolicy GetInputPolicy(const FApplicationEvent& Event, const FIntPoint&) const override
    {
        if (!SurfaceContext)
            return ESurfaceInputPolicy::PassThrough;
        if (SurfaceContext->IsModal())
            return ESurfaceInputPolicy::Modal;
        if (Event.IsKeyboard() || Event.Type == EApplicationEventType::TextInput
            || Event.Type == EApplicationEventType::TextEditing)
            return SurfaceContext->HasKeyboardFocus()
                ? ESurfaceInputPolicy::Handle : ESurfaceInputPolicy::PassThrough;
        if (Event.IsMouse())
            return SurfaceContext->IsPointerOverContent()
                ? ESurfaceInputPolicy::Handle : ESurfaceInputPolicy::Observe;
        return ESurfaceInputPolicy::PassThrough;
    }
    bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint&) override
    {
        return InputCallback ? InputCallback(Event) : false;
    }
    void OnSurfaceFocusChanged(bool bFocused) override
    {
        if (!bFocused && SurfaceContext)
            SurfaceContext->ClearKeyboardFocus();
    }
    ISurfaceContext* GetContext() const { return SurfaceContext; }
    const char* GetLayerName() const override { return "SurfaceContent"; }
    int32_t GetSortOrder() const override { return 10000; }
    void Render(FSurfaceRenderContext& Context) override { (void)Context; }

    bool AddToRenderGraph(
        FRDGBuilder& Graph,
        FSurfaceRenderContext& Context,
        FRDGTextureRef Output,
        bool bFinalLayer,
        bool bClearBeforeDraw) override
    {
        (void)bClearBeforeDraw;
        if (!SurfaceContext || !Renderer || !Renderer->IsInitialized()
            || !Output || LogicalSize.X <= 0 || LogicalSize.Y <= 0)
        {
            return false;
        }

        const FIntRect PhysicalRect = Context.Target.GetRect();
        const FIntPoint ContextLogicalSize = LogicalSize;
        FRDGPassDesc PassDesc;
        PassDesc.Name = "SurfaceContent";
        PassDesc.Type = ERDGPassType::Graphics;
        FRDGTextureAccess& OutputAccess = PassDesc.Textures.Emplace();
        OutputAccess.Texture = Output;
        OutputAccess.Access = ERDGResourceAccess::ReadWrite;
        OutputAccess.State = ERHIResourceState::ShaderResource;
        PassDesc.Execute.BindLambda(
            [this, Output, PhysicalRect, ContextLogicalSize, bFinalLayer](FRDGPassContext& PassContext)
            {
                FSurfaceDrawList DrawList;
                if (!SurfaceContext || !Renderer)
                    return false;
                if (!SurfaceContext->BuildDrawList(DrawList))
                {
                    TELOS_LOG(LogCore, Error,
                        "[Surface] Context '{}' failed to build its draw list.",
                        SurfaceContext->GetName().CStr());
                    return false;
                }

                if (!bLoggedFirstDrawList)
                {
                    TELOS_LOG(LogCore, Info,
                        "[Surface] Context '{}' produced {} draw command(s), {} geometry buffer(s), and {} texture(s).",
                        SurfaceContext->GetName().CStr(),
                        DrawList.Commands.Num(),
                        DrawList.Geometries.Num(),
                        DrawList.Textures.Num());
                    if (DrawList.Commands.IsEmpty())
                    {
                        TELOS_LOG(LogCore, Warning,
                            "[Surface] Context '{}' produced an empty draw list; its documents may have no visible styled content.",
                            SurfaceContext->GetName().CStr());
                    }
                    bLoggedFirstDrawList = true;
                }

                FRenderPass* Pass = PassContext.BeginRenderPass(Output, PhysicalRect, false);
                if (!Pass)
                    return false;

                FSurfaceRendererContext RendererContext;
                RendererContext.NativeCommandContext = Pass;
                RendererContext.LogicalSize = ContextLogicalSize;
                RendererContext.PhysicalRect = PhysicalRect;
                if (!Renderer->Render(DrawList, RendererContext))
                {
                    TELOS_LOG(LogCore, Error,
                        "[Surface] Renderer rejected the draw list for context '{}'.",
                        SurfaceContext->GetName().CStr());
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
        if (SurfaceContext)
            SurfaceContext->Resize(LogicalSize, DensityScale);
    }

    bool ProcessInputEvent(const FSurfaceInputEvent& Event)
    {
        return SurfaceContext && SurfaceContext->ProcessInputEvent(Event);
    }

    void Update()
    {
        if (SurfaceContext)
            SurfaceContext->Update();
    }

private:
    FSurfaceCompositor* Compositor = nullptr;
    FSurfaceRuntime* Runtime = nullptr;
    ISurfaceRenderer* Renderer = nullptr;
    ISurfaceContext* SurfaceContext = nullptr;
    FIntPoint LogicalSize;
    FIntPoint InputSize;
    std::function<bool(const FApplicationEvent&)> InputCallback;
    bool bLoggedFirstDrawList = false;
};

SurfaceWindow::SurfaceWindow(const FSurfaceWindowDefinition& InDefinition)
    : Definition(InDefinition)
{
}

SurfaceWindow::~SurfaceWindow()
{
    DestroyRenderObjects();
}

FRenderDevice* SurfaceWindow::GetRenderDevice() const
{
    return RenderTarget ? RenderTarget->GetResource().GetRenderDevice() : nullptr;
}

ISurfaceContext* SurfaceWindow::GetSurfaceContext() const
{
    return ContentLayer ? ContentLayer->GetContext() : nullptr;
}

bool SurfaceWindow::IsPointerOverContent() const
{
    const ISurfaceContext* Context = GetSurfaceContext();
    return Context && Context->IsPointerOverContent();
}

bool SurfaceWindow::HasSurfaceKeyboardFocus() const
{
    const ISurfaceContext* Context = GetSurfaceContext();
    return Context && Context->HasKeyboardFocus();
}

bool SurfaceWindow::SetPointerCapture(bool bCapture)
{
    if (!NativeWindow)
    {
        if (!bCapture && ViewportManager)
            ViewportManager->ReleasePointerCapture();
        return false;
    }

    if (!bCapture)
    {
        const bool bSuccess = NativeWindow->SetRelativeMouseMode(false);
        if (ViewportManager)
            ViewportManager->ReleasePointerCapture();
        return bSuccess;
    }

    if (!ViewportManager || !ViewportManager->CaptureFocusedTarget())
        return false;
    if (!NativeWindow->SetRelativeMouseMode(true))
    {
        ViewportManager->ReleasePointerCapture();
        return false;
    }
    return true;
}

bool SurfaceWindow::SetPointerCapture(ISurfaceInputTarget& Owner, bool bCapture)
{
    if (!ViewportManager || !NativeWindow)
        return false;

    if (!bCapture)
    {
        ViewportManager->ReleasePointerCapture(&Owner);
        return NativeWindow->SetRelativeMouseMode(false);
    }

    if (!ViewportManager->CapturePointer(Owner))
        return false;
    if (!NativeWindow->SetRelativeMouseMode(true))
    {
        ViewportManager->ReleasePointerCapture(&Owner);
        return false;
    }
    return true;
}

bool SurfaceWindow::IsPointerCaptured() const
{
    return NativeWindow && NativeWindow->IsRelativeMouseMode();
}

bool SurfaceWindow::CreateRenderObjects(
    FRenderDevice& Device, uint32_t Width, uint32_t Height,
    FSurfaceRuntime* Runtime, ISurfaceRenderer* Renderer)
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

    // AddWindow may have used the requested client size because a newly-created,
    // hidden native window can report a zero framebuffer. Publish the validated
    // dimensions passed to this method before resolving the logical game/content
    // sizes; otherwise GetContentResolution() can incorrectly return (0, 0) and
    // SurfaceCore will reject the initial context.
    LastFramebufferWidth = static_cast<int32>(Width);
    LastFramebufferHeight = static_cast<int32>(Height);

    RenderTarget->SetClearColor(FLinearColor(0.055f, 0.065f, 0.085f, 1.0f));
    Compositor = TUniquePtr<FSurfaceCompositor>(new FSurfaceCompositor());
    ViewportManager = TUniquePtr<FSurfaceViewportManager>(new FSurfaceViewportManager(*Compositor));
    const FIntPoint GameSize = GetGameResolution();
    ViewportManager->SetCoordinateSpace(
        FIntPoint(static_cast<int32>(Width), static_cast<int32>(Height)), GameSize);
    ViewportManager->ResizeViewports(GameSize);

    const bool bRuntimeReady = Runtime && Runtime->IsInitialized();
    const bool bRendererReady = Renderer && Renderer->IsInitialized();
    if (bRuntimeReady && bRendererReady)
    {
        ContentLayer = TUniquePtr<FSurfaceContentLayer>(
            new FSurfaceContentLayer(
                *Compositor, *Runtime, *Renderer, GetWindowId(),
                GetContentResolution(), GetGameResolution(), ContentScale,
                [this](const FApplicationEvent& Event) { return ProcessSurfaceInput(Event); }));
        if (!ContentLayer->IsValid())
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Window {} could not create its SurfaceCore content context.",
                GetWindowId());
            ContentLayer.Reset();
        }
        else
        {
            ViewportManager->AddInputTarget(*ContentLayer.Get());
        }
    }
    else
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Window {} has no content layer (runtime initialized={}, renderer initialized={}).",
            GetWindowId(), bRuntimeReady, bRendererReady);
    }
    return true;
}

void SurfaceWindow::DestroyRenderObjects()
{
    if (ViewportManager && ContentLayer)
        ViewportManager->RemoveInputTarget(*ContentLayer.Get());
    ContentLayer.Reset();
    ViewportManager.Reset();
    Compositor.Reset();
    RenderTarget.Reset();
    WindowHandler = nullptr;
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
    if (ContentLayer)
    {
        ContentLayer->Resize(GetContentResolution(), ContentScale);
        ContentLayer->SetInputSize(GetGameResolution());
    }
    return true;
}

bool SurfaceWindow::ProcessSurfaceInput(const FApplicationEvent& Event)
{
    if (!ContentLayer)
        return false;

    if (Event.Type == EApplicationEventType::WindowScaleChanged && Event.ContentScale > 0.0f)
    {
        ContentScale = Event.ContentScale;
        ContentLayer->Resize(GetContentResolution(), ContentScale);
    }

    FSurfaceInputEvent SurfaceEvent;
    SurfaceEvent.Modifiers = static_cast<ESurfaceInputModifier>(Event.Modifiers);
    SurfaceEvent.Key = static_cast<ESurfaceKey>(Event.Key);
    SurfaceEvent.PhysicalKey = static_cast<ESurfaceKey>(Event.PhysicalKey);
    SurfaceEvent.Button = static_cast<ESurfaceMouseButton>(Event.Button);
    SurfaceEvent.bRepeat = Event.bRepeat;
    SurfaceEvent.bFocused = Event.bFocused;
    SurfaceEvent.Text = Event.Text;
    SurfaceEvent.TextStart = Event.TextStart;
    SurfaceEvent.TextLength = Event.TextLength;
    SurfaceEvent.X = Event.MouseX;
    SurfaceEvent.Y = Event.MouseY;
    SurfaceEvent.DeltaX = Event.DeltaX;
    SurfaceEvent.DeltaY = Event.DeltaY;
    SurfaceEvent.WheelX = Event.WheelX;
    SurfaceEvent.WheelY = Event.WheelY;
    SurfaceEvent.ClickCount = Event.ClickCount;

    switch (Event.Type)
    {
    case EApplicationEventType::KeyDown:
        SurfaceEvent.Type = ESurfaceInputEventType::KeyDown;
        break;
    case EApplicationEventType::KeyUp:
        SurfaceEvent.Type = ESurfaceInputEventType::KeyUp;
        break;
    case EApplicationEventType::TextInput:
        SurfaceEvent.Type = ESurfaceInputEventType::TextInput;
        break;
    case EApplicationEventType::TextEditing:
        SurfaceEvent.Type = ESurfaceInputEventType::TextEditing;
        break;
    case EApplicationEventType::MouseEntered:
    case EApplicationEventType::MouseMove:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerMove;
        break;
    case EApplicationEventType::MouseButtonDown:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerButtonDown;
        break;
    case EApplicationEventType::MouseButtonUp:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerButtonUp;
        break;
    case EApplicationEventType::MouseWheel:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerWheel;
        break;
    case EApplicationEventType::MouseLeft:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerLeave;
        break;
    case EApplicationEventType::WindowFocusChanged:
        SurfaceEvent.Type = ESurfaceInputEventType::FocusChanged;
        break;
    default:
        return false;
    }

    if (Event.IsMouse())
    {
        const FIntPoint LogicalSize = GetContentResolution();
        const int32 PhysicalWidth = LastFramebufferWidth > 0 ? LastFramebufferWidth : LogicalSize.X;
        const int32 PhysicalHeight = LastFramebufferHeight > 0 ? LastFramebufferHeight : LogicalSize.Y;
        const float Density = Event.PixelDensity > 0.0f ? Event.PixelDensity : 1.0f;
        if (PhysicalWidth > 0 && PhysicalHeight > 0)
        {
            const float ScaleX = static_cast<float>(LogicalSize.X) / PhysicalWidth;
            const float ScaleY = static_cast<float>(LogicalSize.Y) / PhysicalHeight;
            SurfaceEvent.X *= Density * ScaleX;
            SurfaceEvent.Y *= Density * ScaleY;
            SurfaceEvent.DeltaX *= Density * ScaleX;
            SurfaceEvent.DeltaY *= Density * ScaleY;
        }
    }

    return ContentLayer->ProcessInputEvent(SurfaceEvent);
}

void SurfaceWindow::UpdateContent()
{
    if (ContentLayer)
        ContentLayer->Update();
}
