#include "Application/SurfaceApplication.h"

#include "Application/Application.h"
#include "Input/SurfaceInputHandler.h"
#include "Logging/Log.h"
#include "Render/SurfaceRenderer.h"
#include "Window/SurfaceWindowManager.h"

#include <cassert>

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
    GSurfaceApplication = nullptr;
    Application->Shutdown();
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

void FSurfaceApplication::Initialize()
{
    if (bInitialized)
    {
        return;
    }

    FApplication& Application = FApplication::Get();
    bPreviousAutoExitOnWindowClose = Application.GetAutoExitOnWindowClose();
    Application.SetAutoExitOnWindowClose(false);

    SurfaceRenderer = TUniquePtr<FSurfaceRenderer>(new FSurfaceRenderer());
    WindowManager = TUniquePtr<FSurfaceWindowManager>(new FSurfaceWindowManager());

    // Device creation is lazy in the BGFX backend: the first window swap chain initializes
    // the device. Initialize() here only prepares the RHI abstraction so a missing backend
    // is reported at window creation.
    if (!SurfaceRenderer->Initialize())
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] No RHI device is available yet; window creation will fail.");
    }

    bInitialized = true;
}

void FSurfaceApplication::Shutdown()
{
    // Render targets must go before the native windows they present into, and the device
    // must outlive every render target.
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

    // The drawable size, not the requested client size, is what the swap chain must match.
    int32 FramebufferWidth = 0;
    int32 FramebufferHeight = 0;
    NativeWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);
    if (FramebufferWidth <= 0 || FramebufferHeight <= 0)
    {
        FramebufferWidth = static_cast<int32>(Definition.ClientSize.X);
        FramebufferHeight = static_cast<int32>(Definition.ClientSize.Y);
    }

    if (!SurfaceRenderer->InitializeWindow(
            *Window,
            static_cast<uint32_t>(FramebufferWidth),
            static_cast<uint32_t>(FramebufferHeight)))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create the window's render target.");
        FApplication::Get().DestroyWindow(NativeWindow);
        Window->DetachNativeWindow();
        return false;
    }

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

        SurfaceRenderer->ShutdownWindow(*Window);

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

IRHIDevice* FSurfaceApplication::GetRenderDevice() const
{
    return SurfaceRenderer ? SurfaceRenderer->GetDevice() : nullptr;
}

void FSurfaceApplication::Tick(float DeltaSeconds)
{
    if (!bInitialized)
    {
        return;
    }

    FApplication& Application = FApplication::Get();
    Application.PumpEvents();
    Application.DrainEvents(PendingEvents);

    // Follow every drawable resize before input is routed: mouse coordinates are in
    // window space and viewport hit-testing maps them through the current target size.
    for (const TSharedRef<SurfaceWindow>& Window : Windows)
    {
        if (!Window->NativeWindow)
        {
            continue;
        }

        int32 FramebufferWidth = 0;
        int32 FramebufferHeight = 0;
        Window->NativeWindow->GetFramebufferSize(FramebufferWidth, FramebufferHeight);

        FSurfaceRenderTarget* Target = Window->GetRenderTarget();
        if (!Target || FramebufferWidth <= 0 || FramebufferHeight <= 0)
        {
            continue;
        }

        if (Target->GetWidth() != static_cast<uint32_t>(FramebufferWidth)
            || Target->GetHeight() != static_cast<uint32_t>(FramebufferHeight))
        {
            if (Window->ResizeRenderObjects(
                    static_cast<uint32_t>(FramebufferWidth),
                    static_cast<uint32_t>(FramebufferHeight)))
            {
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
    }

    // Each window's input handler decides which viewport receives the event. The event is
    // still drained afterwards so the engine's global extension point also sees it.
    if (WindowManager)
    {
        for (const FApplicationEvent& Event : PendingEvents)
        {
            WindowManager->RouteEvent(Event);
        }
    }

    if (SurfaceRenderer && SurfaceRenderer->IsInitialized())
    {
        SurfaceRenderer->BeginFrame();

        for (const TSharedRef<SurfaceWindow>& Window : Windows)
        {
            SurfaceRenderer->RenderWindow(*Window, DeltaSeconds);
        }

        SurfaceRenderer->EndFrame();
    }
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
