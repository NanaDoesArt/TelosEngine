#include "Application/SurfaceApplication.h"
#include "HAL/PlatformTime.h"
#include "Async/ThreadContext.h"

#include "Application/Application.h"
#include "Window/SurfaceWindowHandler.h"
#include "Logging/Log.h"
#include "Render/SurfaceRenderer.h"
#include "Window/SurfaceWindowManager.h"
#include "SurfaceCore.h"
#include "Rendering/SurfaceDrawList.h"
#include "Content/SurfacePlatformServices.h"
#include "RenderCore/ShaderProgramFactory.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace
{
    FSurfaceApplication* GSurfaceApplication = nullptr;
}

class FSurfaceApplicationSystemProvider final : public ISurfacePlatformServices
{
public:
    explicit FSurfaceApplicationSystemProvider(FSurfaceWindowManager& InWindowManager)
        : WindowManager(InWindowManager)
    {
    }

    FString GetClipboardText() override
    {
        return FApplication::Get().GetClipboardText();
    }

    void SetClipboardText(const FString& Text) override
    {
        FApplication::Get().SetClipboardText(Text);
    }

    void SetCursor(ESurfaceCursor Cursor) override
    {
        ECursorType NativeCursor = ECursorType::Default;
        switch (Cursor)
        {
        case ESurfaceCursor::Text: NativeCursor = ECursorType::Text; break;
        case ESurfaceCursor::Pointer: NativeCursor = ECursorType::Pointer; break;
        case ESurfaceCursor::Crosshair: NativeCursor = ECursorType::Crosshair; break;
        case ESurfaceCursor::Move: NativeCursor = ECursorType::Move; break;
        case ESurfaceCursor::ResizeAll: NativeCursor = ECursorType::ResizeAll; break;
        case ESurfaceCursor::ResizeHorizontal: NativeCursor = ECursorType::ResizeHorizontal; break;
        case ESurfaceCursor::ResizeVertical: NativeCursor = ECursorType::ResizeVertical; break;
        case ESurfaceCursor::ResizeDiagonalNESW: NativeCursor = ECursorType::ResizeDiagonalNESW; break;
        case ESurfaceCursor::ResizeDiagonalNWSE: NativeCursor = ECursorType::ResizeDiagonalNWSE; break;
        case ESurfaceCursor::Wait: NativeCursor = ECursorType::Wait; break;
        case ESurfaceCursor::NotAllowed: NativeCursor = ECursorType::NotAllowed; break;
        case ESurfaceCursor::Default:
        default:
            break;
        }

        // RmlUi exposes one process-global system interface. A delayed leave or
        // focus callback from another window must not overwrite the cursor selected
        // by the window that currently owns the pointer.
        if (WindowManager.IsDispatchingPointerWindow())
            FApplication::Get().SetCursor(NativeCursor);
    }

    void ActivateTextInput(float CaretX, float CaretY, float LineHeight) override
    {
        SurfaceWindow* Window = WindowManager.GetFocusedWindow();
        if (!Window || !Window->NativeWindow)
        {
            DeactivateTextInput();
            return;
        }

        const FWindowId WindowId = Window->GetWindowId();
        if (bTextInputRequested && RequestedTextInputWindowId != WindowId)
            StopNativeTextInput();

        RequestedTextInputWindowId = WindowId;
        RequestedCaretX = CaretX;
        RequestedCaretY = CaretY;
        RequestedLineHeight = LineHeight;
        bTextInputRequested = true;
        bTextInputSuspended = false;
        ApplyTextInputArea(*Window);
    }

    void DeactivateTextInput() override
    {
        bTextInputRequested = false;
        bTextInputSuspended = false;
        RequestedTextInputWindowId = InvalidWindowId;
        StopNativeTextInput();
    }

    // Native focus loss suspends the platform IME but preserves the RmlUi
    // text-input context and caret request. A real element blur calls
    // DeactivateTextInput() and clears that request instead.
    void SuspendTextInputForWindow(SurfaceWindow& Window)
    {
        if (!bTextInputRequested
            || RequestedTextInputWindowId != Window.GetWindowId())
        {
            return;
        }

        bTextInputSuspended = true;
        StopNativeTextInput();
    }

    void ResumeTextInputForWindow(SurfaceWindow& Window)
    {
        if (!bTextInputRequested || !bTextInputSuspended
            || RequestedTextInputWindowId != Window.GetWindowId()
            || WindowManager.GetFocusedWindow() != &Window
            || !Window.NativeWindow)
        {
            return;
        }

        ApplyTextInputArea(Window);
    }

    void DeactivateForWindow(SurfaceWindow& Window)
    {
        if (RequestedTextInputWindowId == Window.GetWindowId()
            || ActiveTextInputWindowId == Window.GetWindowId())
        {
            DeactivateTextInput();
        }
    }

private:
    void StopNativeTextInput()
    {
        if (ActiveTextInputWindowId == InvalidWindowId)
            return;

        SurfaceWindow* Window = WindowManager.FindWindow(ActiveTextInputWindowId);
        if (Window && Window->NativeWindow)
            Window->NativeWindow->SetTextInputActive(false);

        ActiveTextInputWindowId = InvalidWindowId;
    }

    void ApplyTextInputArea(SurfaceWindow& Window)
    {
        if (!bTextInputRequested || !Window.NativeWindow
            || WindowManager.GetFocusedWindow() != &Window)
        {
            bTextInputSuspended = true;
            StopNativeTextInput();
            return;
        }

        const FWindowId WindowId = Window.GetWindowId();
        if (ActiveTextInputWindowId != InvalidWindowId
            && ActiveTextInputWindowId != WindowId)
        {
            StopNativeTextInput();
        }

        int32 WindowWidth = 0;
        int32 WindowHeight = 0;
        Window.NativeWindow->GetSize(WindowWidth, WindowHeight);
        const FIntPoint ContentSize = Window.GetContentResolution();

        const float ScaleX = ContentSize.X > 0 && WindowWidth > 0
            ? static_cast<float>(WindowWidth) / static_cast<float>(ContentSize.X)
            : 1.0f;
        const float ScaleY = ContentSize.Y > 0 && WindowHeight > 0
            ? static_cast<float>(WindowHeight) / static_cast<float>(ContentSize.Y)
            : 1.0f;

        const int32 AreaX = static_cast<int32>(std::floor(RequestedCaretX * ScaleX));
        const int32 AreaY = static_cast<int32>(std::floor(RequestedCaretY * ScaleY));
        const int32 AreaHeight = std::max(
            1,
            static_cast<int32>(std::ceil(std::max(1.0f, RequestedLineHeight) * ScaleY)));

        Window.NativeWindow->SetTextInputArea(AreaX, AreaY, 1, AreaHeight, 0);
        Window.NativeWindow->SetTextInputActive(true);
        ActiveTextInputWindowId = WindowId;
        bTextInputSuspended = false;
    }

    FSurfaceWindowManager& WindowManager;
    FWindowId ActiveTextInputWindowId = InvalidWindowId;
    FWindowId RequestedTextInputWindowId = InvalidWindowId;
    float RequestedCaretX = 0.0f;
    float RequestedCaretY = 0.0f;
    float RequestedLineHeight = 1.0f;
    bool bTextInputRequested = false;
    bool bTextInputSuspended = false;
};

void FSurfaceApplication::Create()
{
    if (!GSurfaceApplication)
    {
        GSurfaceApplication = new FSurfaceApplication();
    }
}

void FSurfaceApplication::Destroy()
{
    if (!GSurfaceApplication)
    {
        return;
    }

    FSurfaceApplication* Application = GSurfaceApplication;
    // Keep the singleton reachable during Shutdown: window teardown can notify
    // Engine viewport handlers, which share the render-state lock recursively.
    Application->Shutdown();
    GSurfaceApplication = nullptr;
    delete Application;
}

FSurfaceApplication& FSurfaceApplication::Get()
{
    assert(GSurfaceApplication && "FSurfaceApplication::Create() must be called before Get().");
    return *GSurfaceApplication;
}

FSurfaceApplication::~FSurfaceApplication()
{
    Shutdown();
}

void FSurfaceApplication::Initialize(
    FRenderDevice* InDevice,
    IShaderProgramFactory* ShaderPrograms,
    FRenderThreadExecutor InExecuteOnRenderThread)
{
    if (bInitialized)
    {
        return;
    }

    FApplication& Application = FApplication::Get();
    bPreviousAutoExitOnWindowClose = Application.GetAutoExitOnWindowClose();
    Application.SetAutoExitOnWindowClose(false);

    Device = InDevice;
    ExecuteOnRenderThread = InExecuteOnRenderThread;
    WindowManager = TUniquePtr<FSurfaceWindowManager>(new FSurfaceWindowManager());
    PlatformServices = TUniquePtr<ISurfacePlatformServices>(
        new FSurfaceApplicationSystemProvider(*WindowManager));

    SurfaceRuntime = TUniquePtr<FSurfaceRuntime>(new FSurfaceRuntime());
    SurfaceRuntime->SetPlatformServices(PlatformServices.Get());
    if (!SurfaceRuntime->Initialize())
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] SurfaceCore could not initialize its content runtime; content contexts will be unavailable.");
        SurfaceRuntime.Reset();
    }

    if (!Device || !Device->IsInitialized() || !ShaderPrograms)
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] SurfaceRenderer is unavailable because the RenderCore device or shader provider is missing.");
    }
    else if (!ExecuteOnRenderThread)
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] SurfaceRenderer creation requires a synchronous Render Thread executor.");
    }
    else
    {
        const bool bCreationDispatched = ExecuteOnRenderThread([this, ShaderPrograms]()
        {
            SurfaceRenderer = CreateSurfaceRenderer(*Device, *ShaderPrograms);
        });
        if (!bCreationDispatched || !SurfaceRenderer)
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] The concrete Surface renderer could not be initialized on the Render Thread; windows will render without Surface content.");
        }
    }

    bInitialized = true;
}

void FSurfaceApplication::Shutdown()
{
    auto RenderStateLock = LockRenderState();
    // Render targets must go before the native windows they present into. The borrowed
    // RenderCore device is owned by Engine and is not shut down here.
    while (!Windows.IsEmpty())
    {
        TSharedRef<SurfaceWindow> Window = Windows[Windows.Num() - 1];

        ISurfaceWindowHandler* Handler = Window->GetWindowHandler();
        if (Handler)
        {
            Handler->OnSurfaceWindowDestroyed(*Window);
            Window->SetWindowHandler(nullptr);
        }

        if (PlatformServices)
            static_cast<FSurfaceApplicationSystemProvider*>(PlatformServices.Get())->DeactivateForWindow(*Window);
        if (WindowManager)
        {
            WindowManager->UnregisterWindow(*Window);
        }

        Window->DestroyRenderObjects();

        if (Window->NativeWindow)
        {
            FApplication::Get().DestroyWindow(Window->NativeWindow);
            Window->DetachNativeWindow();
        }

        Windows.RemoveAt(Windows.Num() - 1);
    }

    // Keep the manager and its platform-services adapter alive while the runtime
    // releases its contexts; focus teardown may still call DeactivateKeyboard().
    if (SurfaceRuntime)
        SurfaceRuntime->Shutdown();
    SurfaceRuntime.Reset();
    PlatformServices.Reset();
    WindowManager.Reset();

    if (SurfaceRenderer)
    {
        const bool bReleaseDispatched = ExecuteOnRenderThread
            && ExecuteOnRenderThread([this]()
            {
                SurfaceRenderer.Reset();
            });
        if (!bReleaseDispatched)
        {
            TELOS_LOG(LogCore, Error,
                "[Surface] Could not release SurfaceRenderer on the Render Thread; releasing during shutdown as a fallback.");
            SurfaceRenderer.Reset();
        }
    }
    ExecuteOnRenderThread = {};
    Device = nullptr;

    if (bInitialized)
    {
        FApplication::Get().SetAutoExitOnWindowClose(bPreviousAutoExitOnWindowClose);
    }

    bInitialized = false;
}

bool FSurfaceApplication::AddWindow(
    const TSharedRef<SurfaceWindow>& Window,
    bool bShowImmediately)
{
    auto RenderStateLock = LockRenderState();
    if (!bInitialized)
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] Cannot add a window before FSurfaceApplication::Initialize().");
        return false;
    }

    for (const TSharedRef<SurfaceWindow>& Existing : Windows)
    {
        if (Existing.Get() == Window.Get())
        {
            TELOS_LOG(LogCore, Warning, "[Surface] SurfaceWindow is already registered.");
            return false;
        }
    }

    if (Window->IsAttached())
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] SurfaceWindow is already attached to a native window.");
        return false;
    }

    const FSurfaceWindowDefinition& Definition = Window->GetDefinition();
    if (Definition.ClientSize.X <= 0.0f || Definition.ClientSize.Y <= 0.0f)
    {
        TELOS_LOG(LogCore, Error, "[Surface] Cannot create a window with invalid client dimensions.");
        return false;
    }

    FWindow* NativeWindow = FApplication::Get().CreateWindow(Window->MakeNativeDefinition());
    if (!NativeWindow)
    {
        TELOS_LOG(LogCore, Error, "[Surface] Native window creation failed.");
        return false;
    }

    Window->AttachNativeWindow(NativeWindow);
    Window->bMinimized = false;

    int32 FramebufferWidth = 0;
    int32 FramebufferHeight = 0;
    NativeWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);
    if (FramebufferWidth <= 0 || FramebufferHeight <= 0)
    {
        FramebufferWidth = static_cast<int32>(Definition.ClientSize.X);
        FramebufferHeight = static_cast<int32>(Definition.ClientSize.Y);
    }

    if (!Device || !Device->IsInitialized()
        || !Window->CreateRenderObjects(
            *Device,
            static_cast<uint32_t>(FramebufferWidth),
            static_cast<uint32_t>(FramebufferHeight),
            SurfaceRuntime.Get(),
            SurfaceRenderer.Get()))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create the window's render target.");
        FApplication::Get().DestroyWindow(NativeWindow);
        Window->DetachNativeWindow();
        return false;
    }

    Window->LastFramebufferWidth = FramebufferWidth;
    Window->LastFramebufferHeight = FramebufferHeight;
    Windows.Add(Window);
    WindowManager->RegisterWindow(*Window);

    if (bShowImmediately && Definition.bInitiallyVisible)
    {
        Window->Show();
    }

    return true;
}

bool FSurfaceApplication::DestroyWindow(const TSharedRef<SurfaceWindow>& Window)
{
    auto RenderStateLock = LockRenderState();
    for (int32 Index = 0; Index < Windows.Num(); ++Index)
    {
        if (Windows[Index].Get() != Window.Get())
        {
            continue;
        }

        if (PlatformServices)
            static_cast<FSurfaceApplicationSystemProvider*>(PlatformServices.Get())->DeactivateForWindow(*Window);
        WindowManager->UnregisterWindow(*Window);

        ISurfaceWindowHandler* Handler = Window->GetWindowHandler();
        if (Handler)
        {
            Handler->OnSurfaceWindowDestroyed(*Window);
            Window->SetWindowHandler(nullptr);
        }

        Window->DestroyRenderObjects();

        if (Window->NativeWindow)
        {
            FApplication::Get().DestroyWindow(Window->NativeWindow);
            Window->DetachNativeWindow();
        }

        Windows.RemoveAt(Index);
        return true;
    }

    return false;
}

SurfaceWindow* FSurfaceApplication::FindWindow(FWindowId Id) const
{
    if (Id == InvalidWindowId)
    {
        return nullptr;
    }

    for (const TSharedRef<SurfaceWindow>& Window : Windows)
    {
        if (Window->GetWindowId() == Id)
        {
            return Window.Get();
        }
    }

    return nullptr;
}

bool FSurfaceApplication::SetPointerCapture(FWindowId WindowId, bool bCapture)
{
    SurfaceWindow* Window = FindWindow(WindowId);
    return Window && Window->SetPointerCapture(bCapture);
}

ISurfaceRenderer* FSurfaceApplication::GetSurfaceRenderer() const
{
    return SurfaceRenderer.Get();
}

FSurfaceRuntime* FSurfaceApplication::GetSurfaceRuntime() const
{
    return SurfaceRuntime.Get();
}

FSurfaceWindowManager* FSurfaceApplication::GetWindowManager() const
{
    return WindowManager.Get();
}

FRenderDevice* FSurfaceApplication::GetRenderDevice() const
{
    return Device;
}

void FSurfaceApplication::Tick()
{
    if (!bInitialized)
    {
        return;
    }

    FApplication& Application = FApplication::Get();
    Application.PumpEvents();
    TArray<FApplicationEvent> NewEvents;
    Application.DrainEvents(NewEvents);

    {
        auto RenderStateLock = LockRenderState();
        // Apply lifecycle events before input routing. Closing a window can invalidate its
        // viewport manager and native handle, so no later event from the same batch may be
        // dispatched to that window.
        for (const FApplicationEvent& Event : NewEvents)
        {
            if (Event.Type == EApplicationEventType::QuitRequested)
            {
                Application.RequestExit();
                continue;
            }

            SurfaceWindow* Window = FindWindow(Event.WindowId);
            if (!Window)
                continue;

            if (Event.Type == EApplicationEventType::WindowCloseRequested)
                continue; // Process the native close state once, below.

            ISurfaceWindowHandler* WindowHandler = Window->GetWindowHandler();
            if (Event.Type == EApplicationEventType::WindowMinimized)
            {
                Window->bMinimized = true;
                if (WindowHandler)
                    WindowHandler->OnSurfaceWindowMinimized(*Window);
                // Minimization is a focus-loss boundary even on platforms that
                // do not emit a separate native focus-lost event.
                if (WindowManager)
                    WindowManager->ClearWindowFocus(*Window);
                else
                    Window->SetPointerCapture(false);
                if (PlatformServices)
                    static_cast<FSurfaceApplicationSystemProvider*>(PlatformServices.Get())
                        ->SuspendTextInputForWindow(*Window);
                continue;
            }

            if (Event.Type == EApplicationEventType::WindowMaximized)
            {
                if (WindowHandler)
                    WindowHandler->OnSurfaceWindowMaximized(*Window);
                continue;
            }

            if (Event.Type == EApplicationEventType::WindowMoved)
            {
                if (WindowHandler)
                    WindowHandler->OnSurfaceWindowMoved(
                        *Window, Event.PositionX, Event.PositionY);
                continue;
            }

            if (Event.Type == EApplicationEventType::WindowFullscreenChanged)
            {
                if (WindowHandler)
                    WindowHandler->OnSurfaceWindowFullscreenChanged(
                        *Window, Event.bFullscreen);
                continue;
            }

            if (Event.Type == EApplicationEventType::WindowRestored)
            {
                Window->bMinimized = false;
                if (WindowHandler)
                    WindowHandler->OnSurfaceWindowRestored(*Window);
                // Force swap-chain/target reconciliation even when the restored
                // drawable dimensions match the dimensions from before minimization.
                Window->LastFramebufferWidth = 0;
                Window->LastFramebufferHeight = 0;
                continue;
            }

            if (Event.Type == EApplicationEventType::WindowResized
                || Event.Type == EApplicationEventType::WindowScaleChanged)
            {
                Window->bMinimized = false;
            }
        }
    }

    // FWindow::RequestClose() and native close-button events both set ShouldClose().
    // Polling that state here gives them identical policy and avoids processing a native
    // close event twice.
    {
        auto RenderStateLock = LockRenderState();
        for (int32 Index = Windows.Num() - 1; Index >= 0; --Index)
        {
            TSharedRef<SurfaceWindow> Window = Windows[Index];
            if (!Window->NativeWindow || !Window->NativeWindow->ShouldClose())
                continue;

            ISurfaceWindowHandler* Handler = Window->GetWindowHandler();
            if (Handler && !Handler->OnSurfaceWindowCloseRequested(*Window))
            {
                Window->NativeWindow->CancelCloseRequest();
                continue;
            }

            const bool bWasLastWindow = Windows.Num() == 1;
            DestroyWindow(Window);
            if (bWasLastWindow && bPreviousAutoExitOnWindowClose)
                Application.RequestExit();
        }
    }

    // Reconcile native drawable sizes after lifecycle events. Minimized windows report
    // zero-sized framebuffers and are intentionally left untouched until restored.
    for (const TSharedRef<SurfaceWindow>& Window : Windows)
    {
        if (!Window->NativeWindow || Window->bMinimized)
            continue;

        int32 FramebufferWidth = 0;
        int32 FramebufferHeight = 0;
        Window->NativeWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);

        if (FramebufferWidth <= 0 || FramebufferHeight <= 0
            || (Window->LastFramebufferWidth == FramebufferWidth
                && Window->LastFramebufferHeight == FramebufferHeight))
        {
            continue;
        }

        auto RenderStateLock = LockRenderState();
        if (Window->ResizeRenderObjects(
                static_cast<uint32_t>(FramebufferWidth),
                static_cast<uint32_t>(FramebufferHeight)))
        {
            Window->LastFramebufferWidth = FramebufferWidth;
            Window->LastFramebufferHeight = FramebufferHeight;

            ISurfaceWindowHandler* Handler = Window->GetWindowHandler();
            if (Handler)
            {
                Handler->OnSurfaceResize(
                    *Window,
                    static_cast<uint32_t>(FramebufferWidth),
                    static_cast<uint32_t>(FramebufferHeight));
            }
        }
    }

    // Route ordinary input only after lifecycle handling. Events for a window closed
    // earlier in this batch are ignored because it is no longer registered.
    {
        auto RenderStateLock = LockRenderState();
        for (const FApplicationEvent& Event : NewEvents)
        {
            if (Event.Type == EApplicationEventType::WindowCloseRequested
                || Event.Type == EApplicationEventType::WindowMinimized
                || Event.Type == EApplicationEventType::WindowMaximized
                || Event.Type == EApplicationEventType::WindowRestored
                || Event.Type == EApplicationEventType::WindowMoved
                || Event.Type == EApplicationEventType::WindowFullscreenChanged
                || Event.Type == EApplicationEventType::QuitRequested)
                continue;
            SurfaceWindow* Window = FindWindow(Event.WindowId);
            if (!Window || !WindowManager)
                continue;

            FSurfaceApplicationSystemProvider* SystemProvider = PlatformServices
                ? static_cast<FSurfaceApplicationSystemProvider*>(PlatformServices.Get())
                : nullptr;

            if (Event.Type == EApplicationEventType::WindowFocusChanged
                && Event.bFocused && SystemProvider)
            {
                SurfaceWindow* PreviousFocusedWindow = WindowManager->GetFocusedWindow();
                if (PreviousFocusedWindow && PreviousFocusedWindow != Window)
                    SystemProvider->SuspendTextInputForWindow(*PreviousFocusedWindow);
            }

            WindowManager->RouteEvent(Event);

            if (Event.Type == EApplicationEventType::WindowFocusChanged)
            {
                if (ISurfaceWindowHandler* Handler = Window->GetWindowHandler())
                    Handler->OnSurfaceWindowFocusChanged(*Window, Event.bFocused);
            }

            if (SystemProvider && Event.Type == EApplicationEventType::WindowFocusChanged)
            {
                if (Event.bFocused)
                    SystemProvider->ResumeTextInputForWindow(*Window);
                else
                    SystemProvider->SuspendTextInputForWindow(*Window);
            }
        }
    }
}

void FSurfaceApplication::Update()
{
    if (!bInitialized)
        return;

    auto RenderStateLock = LockRenderState();
    // Called after World::Tick so data-bound documents observe this frame's
    // gameplay state. RenderFrame owns the same lock on the Render Thread.
    for (const TSharedRef<SurfaceWindow>& Window : Windows)
        if (!Window->bMinimized)
            Window->UpdateContent();
}

void FSurfaceApplication::RenderFrame(
    float DeltaSeconds,
    const std::function<void()>& BeforeSurfaceRender,
    double* OutSurfaceRenderMs)
{
    if (!FThreadContext::CheckRenderThread("FSurfaceApplication::RenderFrame"))
        return;
    auto RenderStateLock = LockRenderState();
    if (OutSurfaceRenderMs)
        *OutSurfaceRenderMs = 0.0;

    // Scene rendering is independent of whether a window compositor is currently
    // available, preserving the old Engine ordering for headless/failed-surface cases.
    if (BeforeSurfaceRender)
        BeforeSurfaceRender();

    if (!bInitialized || !Device || !Device->IsInitialized())
        return;

    const double SurfaceStartSeconds =
        OutSurfaceRenderMs ? FPlatformTime::Seconds() : 0.0;

    // Context destruction can retire draw resources without another content
    // context producing a draw list. Drain those handles independently of any
    // window pass so the renderer releases its GPU cache even when no Surface
    // document remains alive.
    if (SurfaceRuntime && SurfaceRenderer && SurfaceRenderer->IsInitialized())
    {
        FSurfaceDrawList ReleasedResources;
        if (SurfaceRuntime->CollectReleasedResources(ReleasedResources)
            && !SurfaceRenderer->ReleaseResources(ReleasedResources))
        {
            TELOS_LOG(LogCore, Error,
                "[Surface] Failed to retire released Surface GPU resources on the Render Thread.");
        }
    }

    for (const TSharedRef<SurfaceWindow>& Window : Windows)
    {
        if (Window->bMinimized)
            continue;

        FSurfaceRenderTarget* Target = Window->GetRenderTarget();
        FSurfaceCompositor* Compositor = Window->GetCompositor();
        if (!Target || !Target->IsValid() || !Compositor)
            continue;

        FRenderTargetResource& Resource = Target->GetResource();
        FSurfaceRenderContext Context{ Resource, DeltaSeconds, Window->GetGameCoordinateSpace() };
        Context.BackgroundColor = Target->GetClearColor();

        if (!Resource.BeginFrame())
            continue;

        Compositor->Render(Context);
        if (Resource.IsFrameActive() && !Resource.EndFrame())
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Failed to complete and present the window frame.");
        }
    }

    if (OutSurfaceRenderMs)
    {
        *OutSurfaceRenderMs =
            (FPlatformTime::Seconds() - SurfaceStartSeconds) * 1000.0;
    }
}

void FSurfaceApplication::Render(float DeltaSeconds)
{
    RenderFrame(DeltaSeconds, std::function<void()>(), nullptr);
}

bool FSurfaceApplication::IsExitRequested() const
{
    return bInitialized && FApplication::Get().IsExitRequested();
}
