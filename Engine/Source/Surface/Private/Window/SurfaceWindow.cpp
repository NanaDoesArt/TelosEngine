#include "Window/SurfaceWindow.h"

#include "Core.h"
#include "Input/SurfaceInputRouter.h"
#include "RenderCore/RenderGraphResources.h"
#include "SurfaceCore.h"

#include <cstdio>
#include <cmath>
#include <limits>
#include <functional>

class FSurfaceContentLayer final : public ISurfaceRenderLayer, public ISurfaceInputTarget
{
public:
    FSurfaceContentLayer(
        FSurfaceCompositor& InCompositor,
        FSurfaceRuntime& InRuntime,
        ISurfaceRenderer& InRenderer,
        FWindowId WindowId,
        const FSurfaceCoordinateSpace& InCoordinateSpace,
        const FSurfaceCoordinateSpace& InInputCoordinateSpace,
        std::function<bool(const FApplicationEvent&)> InInputCallback)
        : Compositor(&InCompositor), Runtime(&InRuntime), Renderer(&InRenderer),
          CoordinateSpace(InCoordinateSpace), InputCoordinateSpace(InInputCoordinateSpace),
          InputCallback(eastl::move(InInputCallback))
    {
        char ContextName[48]{};
        std::snprintf(ContextName, sizeof(ContextName), "SurfaceWindow_%u", WindowId);
        FSurfaceContextDesc Desc;
        Desc.Name = ContextName;
        Desc.CoordinateSpace = CoordinateSpace;
        SurfaceContext = Runtime->CreateContext(Desc);
        if (!SurfaceContext)
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Failed to create the content context for window {} (logical size {}x{}).",
                WindowId, CoordinateSpace.LogicalSize.X, CoordinateSpace.LogicalSize.Y);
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
    void SetInputCoordinateSpace(const FSurfaceCoordinateSpace& InCoordinateSpace)
    {
        InputCoordinateSpace = InCoordinateSpace;
    }
    const FSurfaceCoordinateSpace& GetCoordinateSpace() const { return CoordinateSpace; }
    bool IsInputTargetValid() const override { return IsValid(); }
    FIntRect GetInputRect() const override
    {
        return FIntRect(0, 0,
            InputCoordinateSpace.LogicalSize.X, InputCoordinateSpace.LogicalSize.Y);
    }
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
        if (Event.IsNonMousePointer())
        {
            const FSurfaceCoordinateSpace ContentSpace = SurfaceContext->GetCoordinateSpace();
            if (!InputCoordinateSpace.IsValid() || !ContentSpace.IsValid())
                return ESurfaceInputPolicy::Observe;

            // Match ProcessSurfaceInput exactly: preserve the platform's
            // fractional window coordinates through density and content scaling.
            const float Density = Event.PixelDensity > 0.0f ? Event.PixelDensity : 1.0f;
            const FVector2f ContentPoint = ContentSpace.PhysicalToLogical(
                FVector2f(Event.PointerX * Density, Event.PointerY * Density));
            return SurfaceContext->IsPointerOverContentAt(ContentPoint)
                ? ESurfaceInputPolicy::Handle : ESurfaceInputPolicy::Observe;
        }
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
            || !Output || !CoordinateSpace.IsValid())
        {
            return false;
        }

        const FIntRect PhysicalRect = Context.Target.GetRect();
        const FIntPoint ContextLogicalSize = CoordinateSpace.LogicalSize;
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

    void Resize(const FSurfaceCoordinateSpace& InCoordinateSpace)
    {
        if (!InCoordinateSpace.IsValid())
            return;
        CoordinateSpace = InCoordinateSpace;
        if (SurfaceContext)
            SurfaceContext->Resize(CoordinateSpace);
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
    FSurfaceCoordinateSpace CoordinateSpace;
    FSurfaceCoordinateSpace InputCoordinateSpace;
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

void SurfaceWindow::SetTitle(const FString& Title)
{
    Definition.Title = Title;
    if (NativeWindow)
        NativeWindow->SetTitle(Title);
}

bool SurfaceWindow::SetClientSize(const FVector2D& Size)
{
    if (!std::isfinite(Size.X) || !std::isfinite(Size.Y)
        || Size.X <= 0.0f || Size.Y <= 0.0f
        || static_cast<double>(Size.X) > static_cast<double>(std::numeric_limits<int32>::max())
        || static_cast<double>(Size.Y) > static_cast<double>(std::numeric_limits<int32>::max()))
    {
        return false;
    }

    const int32 Width = static_cast<int32>(std::lround(Size.X));
    const int32 Height = static_cast<int32>(std::lround(Size.Y));
    if (Width <= 0 || Height <= 0)
        return false;

    if (NativeWindow && !NativeWindow->SetSize(Width, Height))
        return false;

    Definition.ClientSize = FVector2D(
        static_cast<float>(Width), static_cast<float>(Height));
    return true;
}

bool SurfaceWindow::GetPosition(FIntPoint& OutPosition) const
{
    OutPosition = FIntPoint();
    return NativeWindow
        && NativeWindow->GetPosition(OutPosition.X, OutPosition.Y);
}

FIntPoint SurfaceWindow::GetPosition() const
{
    FIntPoint Position;
    GetPosition(Position);
    return Position;
}

bool SurfaceWindow::SetPosition(const FIntPoint& Position)
{
    return NativeWindow && NativeWindow->SetPosition(Position.X, Position.Y);
}

bool SurfaceWindow::SetResizable(bool bResizable)
{
    if (NativeWindow && !NativeWindow->SetResizable(bResizable))
        return false;

    Definition.bResizable = bResizable;
    return true;
}

bool SurfaceWindow::Focus()
{
    return NativeWindow && NativeWindow->Focus();
}

bool SurfaceWindow::Minimize()
{
    return NativeWindow && NativeWindow->Minimize();
}

bool SurfaceWindow::Maximize()
{
    return NativeWindow && NativeWindow->Maximize();
}

bool SurfaceWindow::Restore()
{
    return NativeWindow && NativeWindow->Restore();
}

bool SurfaceWindow::IsFocused() const
{
    return NativeWindow && NativeWindow->IsFocused();
}

bool SurfaceWindow::IsMaximized() const
{
    return NativeWindow && NativeWindow->IsMaximized();
}

bool SurfaceWindow::SetFullscreen(bool bFullscreen)
{
    return NativeWindow && NativeWindow->SetFullscreen(bFullscreen);
}

bool SurfaceWindow::IsFullscreen() const
{
    return NativeWindow && NativeWindow->IsFullscreen();
}

FSurfaceCoordinateSpace SurfaceWindow::GetGameCoordinateSpace() const
{
    int32 Width = LastFramebufferWidth;
    int32 Height = LastFramebufferHeight;
    if (Width <= 0 || Height <= 0)
        GetFramebufferSize(Width, Height);
    FSurfaceCoordinateSpace Result;
    Result.PhysicalSize = FIntPoint(Width, Height);
    Result.LogicalSize = GetGameResolution();
    Result.DensityScale = ContentScale;
    return Result;
}

FSurfaceCoordinateSpace SurfaceWindow::GetContentCoordinateSpace() const
{
    FSurfaceCoordinateSpace Result = GetGameCoordinateSpace();
    Result.LogicalSize = GetContentResolution();
    return Result;
}

FRenderDevice* SurfaceWindow::GetRenderDevice() const
{
    return RenderTarget ? RenderTarget->GetResource().GetRenderDevice() : nullptr;
}

ISurfaceContext* SurfaceWindow::GetSurfaceContext() const
{
    return ContentLayer ? ContentLayer->GetContext() : nullptr;
}

bool SurfaceWindow::SetPointerCapture(bool bCapture)
{
    if (!NativeWindow)
    {
        if (!bCapture && InputRouter)
            InputRouter->ReleasePointerCapture();
        return false;
    }

    if (!bCapture)
    {
        const bool bSuccess = NativeWindow->SetRelativeMouseMode(false);
        if (InputRouter)
            InputRouter->ReleasePointerCapture();
        return bSuccess;
    }

    if (!InputRouter || !InputRouter->CaptureFocusedTarget())
        return false;
    if (!NativeWindow->SetRelativeMouseMode(true))
    {
        InputRouter->ReleasePointerCapture();
        return false;
    }
    return true;
}

bool SurfaceWindow::SetPointerCapture(ISurfaceInputTarget& Owner, bool bCapture)
{
    if (!InputRouter)
        return false;

    if (!bCapture)
    {
        if (InputRouter->GetCapturedInputTarget() != &Owner)
            return false;
        InputRouter->ReleasePointerCapture(&Owner);
        return NativeWindow ? NativeWindow->SetRelativeMouseMode(false) : true;
    }

    if (!NativeWindow || !InputRouter->CapturePointer(Owner))
        return false;
    if (!NativeWindow->SetRelativeMouseMode(true))
    {
        InputRouter->ReleasePointerCapture(&Owner);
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
    InputRouter = TUniquePtr<FSurfaceInputRouter>(new FSurfaceInputRouter());
    const FSurfaceCoordinateSpace GameCoordinateSpace = GetGameCoordinateSpace();
    InputRouter->SetCoordinateSpace(GameCoordinateSpace);
    ViewportManager = TUniquePtr<FSurfaceViewportManager>(
        new FSurfaceViewportManager(*Compositor, *InputRouter));
    ViewportManager->ResizeViewports(GameCoordinateSpace);

    const bool bRuntimeReady = Runtime && Runtime->IsInitialized();
    const bool bRendererReady = Renderer && Renderer->IsInitialized();
    if (bRuntimeReady && bRendererReady)
    {
        ContentLayer = TUniquePtr<FSurfaceContentLayer>(
            new FSurfaceContentLayer(
                *Compositor, *Runtime, *Renderer, GetWindowId(),
                GetContentCoordinateSpace(), GetGameCoordinateSpace(),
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
            InputRouter->AddInputTarget(*ContentLayer.Get());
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
    if (IsPointerCaptured())
        SetPointerCapture(false);
    if (InputRouter && ContentLayer)
        InputRouter->RemoveInputTarget(*ContentLayer.Get());
    ContentLayer.Reset();
    ViewportManager.Reset();
    InputRouter.Reset();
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

    const FSurfaceCoordinateSpace GameCoordinateSpace = GetGameCoordinateSpace();
    InputRouter->SetCoordinateSpace(GameCoordinateSpace);
    ViewportManager->ResizeViewports(GameCoordinateSpace);
    if (ContentLayer)
    {
        ContentLayer->Resize(GetContentCoordinateSpace());
        ContentLayer->SetInputCoordinateSpace(GameCoordinateSpace);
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
        ContentLayer->Resize(GetContentCoordinateSpace());
    }

    FSurfaceInputEvent SurfaceEvent;
    SurfaceEvent.Modifiers = static_cast<ESurfaceInputModifier>(Event.Modifiers);
    SurfaceEvent.Key = static_cast<ESurfaceKey>(Event.Key);
    SurfaceEvent.PhysicalKey = static_cast<ESurfaceKey>(Event.PhysicalKey);
    SurfaceEvent.Button = static_cast<ESurfaceMouseButton>(Event.Button);
    SurfaceEvent.PointerType = Event.IsNonMousePointer()
        ? static_cast<ESurfacePointerType>(Event.PointerDevice)
        : ESurfacePointerType::Mouse;
    SurfaceEvent.PointerDeviceId = Event.PointerDeviceId;
    SurfaceEvent.PointerId = Event.PointerId;
    SurfaceEvent.PointerButton = Event.PointerButton;
    SurfaceEvent.Pressure = Event.PointerPressure;
    SurfaceEvent.TiltX = Event.PointerTiltX;
    SurfaceEvent.TiltY = Event.PointerTiltY;
    SurfaceEvent.Rotation = Event.PointerRotation;
    SurfaceEvent.bPointerInContact = Event.bPointerInContact;
    SurfaceEvent.bPointerEraser = Event.bPointerEraser;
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

    if (Event.IsNonMousePointer())
    {
        SurfaceEvent.X = Event.PointerX;
        SurfaceEvent.Y = Event.PointerY;
        SurfaceEvent.DeltaX = Event.PointerDeltaX;
        SurfaceEvent.DeltaY = Event.PointerDeltaY;
    }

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
    case EApplicationEventType::PointerLeave:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerLeave;
        break;
    case EApplicationEventType::PointerMove:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerMove;
        break;
    case EApplicationEventType::PointerButtonDown:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerButtonDown;
        break;
    case EApplicationEventType::PointerButtonUp:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerButtonUp;
        break;
    case EApplicationEventType::PointerCancel:
        SurfaceEvent.Type = ESurfaceInputEventType::PointerCancel;
        break;
    case EApplicationEventType::WindowFocusChanged:
        SurfaceEvent.Type = ESurfaceInputEventType::FocusChanged;
        break;
    default:
        return false;
    }

    if (Event.IsPointer())
    {
        const float Density = Event.PixelDensity > 0.0f ? Event.PixelDensity : 1.0f;
        const FSurfaceCoordinateSpace& CoordinateSpace = ContentLayer->GetCoordinateSpace();
        const float PointerX = Event.IsNonMousePointer() ? Event.PointerX : Event.MouseX;
        const float PointerY = Event.IsNonMousePointer() ? Event.PointerY : Event.MouseY;
        const float DeltaX = Event.IsNonMousePointer() ? Event.PointerDeltaX : Event.DeltaX;
        const float DeltaY = Event.IsNonMousePointer() ? Event.PointerDeltaY : Event.DeltaY;
        const FVector2f LogicalPosition = CoordinateSpace.PhysicalToLogical(
            FVector2f(PointerX * Density, PointerY * Density));
        const FVector2f LogicalDelta = CoordinateSpace.PhysicalToLogical(
            FVector2f(DeltaX * Density, DeltaY * Density));
        SurfaceEvent.X = LogicalPosition.X;
        SurfaceEvent.Y = LogicalPosition.Y;
        SurfaceEvent.DeltaX = LogicalDelta.X;
        SurfaceEvent.DeltaY = LogicalDelta.Y;
    }

    return ContentLayer->ProcessInputEvent(SurfaceEvent);
}

void SurfaceWindow::UpdateContent()
{
    if (ContentLayer)
        ContentLayer->Update();
}
