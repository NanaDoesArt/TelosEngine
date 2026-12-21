#include "Application/SurfaceApplication.h"

#include "Application/Application.h"
#include "Input/SurfaceInputHandler.h"
#include "Logging/Log.h"
#include "Render/SurfaceRenderer.h"
#include "Window/SurfaceWindowManager.h"

#include <cassert>
#include <chrono>

namespace
{
    FSurfaceApplication* GSurfaceApplication = nullptr;
}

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

void FSurfaceApplication::Initialize(FRenderDevice* InDevice)
{
    if (bInitialized)
    {
        return;
    }

    FApplication& Application = FApplication::Get();
    bPreviousAutoExitOnWindowClose = Application.GetAutoExitOnWindowClose();
    Application.SetAutoExitOnWindowClose(false);

    SurfaceRenderer = TUniquePtr<FSurfaceRenderer>(
        new FSurfaceRenderer(InDevice));
    WindowManager = TUniquePtr<FSurfaceWindowManager>(new FSurfaceWindowManager());

    if (!SurfaceRenderer->Initialize())
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Compositor initialization failed; window creation will fail.");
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

        ISurfaceInputHandler* Handler = Window->GetInputHandler();
        if (Handler)
        {
            Handler->OnSurfaceWindowDestroyed(*Window);
            Window->SetInputHandler(nullptr);
        }

        if (WindowManager)
        {
            WindowManager->UnregisterWindow(*Window);
        }

        if (SurfaceRenderer)
        {
            SurfaceRenderer->ShutdownWindow(*Window);
        }

        if (Window->NativeWindow)
        {
            FApplication::Get().DestroyWindow(Window->NativeWindow);
            Window->DetachNativeWindow();
        }

        Windows.RemoveAt(Windows.Num() - 1);
    }

    PendingEvents.Empty();

    WindowManager.Reset();
    SurfaceRenderer.Reset();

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

    int32 FramebufferWidth = 0;
    int32 FramebufferHeight = 0;
    NativeWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);
    if (FramebufferWidth <= 0 || FramebufferHeight <= 0)
    {
        FramebufferWidth = static_cast<int32>(Definition.ClientSize.X);
        FramebufferHeight = static_cast<int32>(Definition.ClientSize.Y);
    }

    if (!SurfaceRenderer || !SurfaceRenderer->InitializeWindow(
            *Window,
            static_cast<uint32_t>(FramebufferWidth),
            static_cast<uint32_t>(FramebufferHeight)))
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

        WindowManager->UnregisterWindow(*Window);

        ISurfaceInputHandler* Handler = Window->GetInputHandler();
        if (Handler)
        {
            Handler->OnSurfaceWindowDestroyed(*Window);
            Window->SetInputHandler(nullptr);
        }

        if (SurfaceRenderer)
        {
            SurfaceRenderer->ShutdownWindow(*Window);
        }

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

FSurfaceRenderer* FSurfaceApplication::GetSurfaceRenderer() const
{
    return SurfaceRenderer.Get();
}

FSurfaceWindowManager* FSurfaceApplication::GetWindowManager() const
{
    return WindowManager.Get();
}

FRenderDevice* FSurfaceApplication::GetRenderDevice() const
{
    return SurfaceRenderer ? SurfaceRenderer->GetRenderDevice() : nullptr;
}

void FSurfaceApplication::Tick()
{
    if (!bInitialized)
    {
        return;
    }

    FApplication& Application = FApplication::Get();
    Application.PumpEvents();
    Application.DrainEvents(PendingEvents);

    for (const TSharedRef<SurfaceWindow>& Window : Windows)
    {
        if (!Window->NativeWindow)
        {
            continue;
        }

        int32 FramebufferWidth = 0;
        int32 FramebufferHeight = 0;
        Window->NativeWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);

        if (FramebufferWidth <= 0 || FramebufferHeight <= 0
            || (Window->LastFramebufferWidth == FramebufferWidth
                && Window->LastFramebufferHeight == FramebufferHeight))
        {
            continue;
        }

        // Only a real resize takes the render-state lock. Normal event pumping and
        // gameplay can continue while the previous frame is being rendered.
        auto RenderStateLock = LockRenderState();
        if (Window->ResizeRenderObjects(
                static_cast<uint32_t>(FramebufferWidth),
                static_cast<uint32_t>(FramebufferHeight)))
        {
            // Publish the applied dimensions before notifying viewport layers; their
            // GameResolution query must observe the same size as the resized targets.
            Window->LastFramebufferWidth = FramebufferWidth;
            Window->LastFramebufferHeight = FramebufferHeight;

            ISurfaceInputHandler* Handler = Window->GetInputHandler();
            if (Handler)
            {
                Handler->OnSurfaceResize(
                    *Window,
                    static_cast<uint32_t>(FramebufferWidth),
                    static_cast<uint32_t>(FramebufferHeight));
            }
        }
    }

    if (WindowManager)
    {
        for (const FApplicationEvent& Event : PendingEvents)
        {
            WindowManager->RouteEvent(Event);
        }
    }

}

void FSurfaceApplication::RenderFrame(
    float DeltaSeconds,
    const std::function<void()>& BeforeSurfaceRender,
    double* OutSurfaceRenderMs)
{
    auto RenderStateLock = LockRenderState();
    if (OutSurfaceRenderMs)
        *OutSurfaceRenderMs = 0.0;

    // Scene rendering is independent of whether a window compositor is currently
    // available, preserving the old Engine ordering for headless/failed-surface cases.
    if (BeforeSurfaceRender)
        BeforeSurfaceRender();

    if (!bInitialized || !SurfaceRenderer || !SurfaceRenderer->IsInitialized())
        return;

    const std::chrono::steady_clock::time_point SurfaceStart =
        OutSurfaceRenderMs ? std::chrono::steady_clock::now()
                           : std::chrono::steady_clock::time_point{};

    for (const TSharedRef<SurfaceWindow>& Window : Windows)
        SurfaceRenderer->RenderWindow(*Window, DeltaSeconds);

    if (OutSurfaceRenderMs)
    {
        *OutSurfaceRenderMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - SurfaceStart).count();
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

void FSurfaceApplication::DrainEvents(TArray<FApplicationEvent>& OutEvents)
{
    for (FApplicationEvent& Event : PendingEvents)
    {
        OutEvents.Add(eastl::move(Event));
    }

    PendingEvents.Empty();
}
