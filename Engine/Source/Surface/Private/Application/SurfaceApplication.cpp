#include "Application/SurfaceApplication.h"

#include "Application/Application.h"
#include "Logging/Log.h"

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
    bInitialized = true;
}

void FSurfaceApplication::Shutdown()
{
    // Surface windows must release their native FWindows before the Application backend shuts
    // down. FApplication remains independently owned by the Application module.
    while (!Windows.IsEmpty())
    {
        TSharedPtr<SurfaceWindow> Window = Windows[Windows.Num() - 1];

        if (Window.IsValid() && Window->NativeWindow)
        {
            FApplication::Get().DestroyWindow(Window->NativeWindow);
            Window->DetachNativeWindow();
        }

        Windows.RemoveAt(Windows.Num() - 1);
    }

    PendingEvents.Empty();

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

    for (const TSharedPtr<SurfaceWindow>& Existing : Windows)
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
    Windows.Add(Window.ToSharedPtr());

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

    for (const TSharedPtr<SurfaceWindow>& Window : Windows)
    {
        if (Window.IsValid() && Window->GetWindowId() == Id)
        {
            return Window.Get();
        }
    }

    return nullptr;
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
