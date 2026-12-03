#include "Application/Application.h"

#include "Platform/PlatformApplication.h"
#include "Platform/PlatformWindow.h"
#include "Platform/PlatformBackend.h"
#include "Logging/Log.h"

FApplication& FApplication::Get()
{
    static FApplication Instance;
    return Instance;
}

FApplication::FApplication() = default;

FApplication::~FApplication()
{
    Shutdown();
}

bool FApplication::IsInitialized() const
{
    return PlatformApplication.IsValid();
}

void FApplication::SetHeadless(bool bInHeadless)
{
    if (PlatformApplication.IsValid() || !Windows.IsEmpty())
    {
        TELOS_LOG(
            LogCore,
            Warning,
            "[Application] SetHeadless() must be called before initialization.");
        return;
    }

    bHeadless = bInHeadless;
}

bool FApplication::EnsureInitialized()
{
    if (PlatformApplication.IsValid())
    {
        return true;
    }

    PlatformApplication.Reset(CreatePlatformApplication());

    if (!PlatformApplication.IsValid())
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[Application] Failed to create the platform backend.");
        return false;
    }

    if (!PlatformApplication->Initialize(bHeadless))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[Application] Platform backend initialization failed.");

        PlatformApplication.Reset();
        return false;
    }

    return true;
}

FWindow* FApplication::CreateWindow(const FWindowDefinition& Definition)
{
    if (Definition.Width <= 0 || Definition.Height <= 0)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[Application] Cannot create a window with invalid dimensions.");
        return nullptr;
    }

    if (!EnsureInitialized())
    {
        return nullptr;
    }

    FPlatformWindow* PlatformWindow =
        PlatformApplication->CreateWindow(Definition);

    if (!PlatformWindow)
    {
        return nullptr;
    }

    FWindow* Window = new FWindow(
        PlatformApplication.Get(),
        PlatformWindow,
        Definition);

    Windows.Add(Window);

    TELOS_LOG(
        LogCore,
        Info,
        "[Application] Created window '{}' ({}x{}).",
        Definition.Title.CStr(),
        Definition.Width,
        Definition.Height);

    return Window;
}

void FApplication::DestroyWindow(FWindow* Window)
{
    if (!Window)
    {
        return;
    }

    if (!Windows.Remove(Window))
    {
        TELOS_LOG(
            LogCore,
            Warning,
            "[Application] Attempted to destroy a window not owned by this application.");
        return;
    }

    delete Window;
}

FWindow* FApplication::FindWindow(FWindowId Id) const
{
    if (Id == InvalidWindowId)
    {
        return nullptr;
    }

    for (FWindow* Window : Windows)
    {
        if (Window && Window->GetId() == Id)
        {
            return Window;
        }
    }

    return nullptr;
}

void FApplication::PumpEvents()
{
    if (!PlatformApplication.IsValid())
    {
        return;
    }

    PlatformApplication->PumpMessages(PendingEvents);

    for (const FApplicationEvent& Event : PendingEvents)
    {
        if (Event.Type == EApplicationEventType::QuitRequested)
        {
            bExitRequested = true;
            return;
        }

        if (bAutoExitOnWindowClose &&
            Event.Type == EApplicationEventType::WindowCloseRequested)
        {
            bExitRequested = true;
            return;
        }
    }

    if (bAutoExitOnWindowClose)
    {
        for (const FWindow* Window : Windows)
        {
            if (Window && Window->ShouldClose())
            {
                bExitRequested = true;
                return;
            }
        }
    }
}

void FApplication::DrainEvents(TArray<FApplicationEvent>& Out)
{
    for (FApplicationEvent& Event : PendingEvents)
    {
        Out.Add(eastl::move(Event));
    }

    PendingEvents.Empty();
}

void FApplication::InjectEvent(const FApplicationEvent& Event)
{
    PendingEvents.Add(Event);

    if (Event.Type == EApplicationEventType::QuitRequested)
    {
        bExitRequested = true;
    }
    else if (Event.Type == EApplicationEventType::WindowCloseRequested &&
             bAutoExitOnWindowClose)
    {
        bExitRequested = true;
    }
}

FString FApplication::GetClipboardText()
{
    return PlatformApplication.IsValid()
        ? PlatformApplication->GetClipboardText()
        : FString();
}

void FApplication::SetClipboardText(const FString& Text)
{
    if (PlatformApplication.IsValid())
    {
        PlatformApplication->SetClipboardText(Text.CStr());
    }
}

void FApplication::SetCursor(ECursorType Cursor)
{
    if (PlatformApplication.IsValid())
    {
        PlatformApplication->SetCursor(Cursor);
    }
}

void FApplication::Shutdown()
{
    // Destroy windows before shutting down the backend.
    for (FWindow* Window : Windows)
    {
        delete Window;
    }

    Windows.Empty();
    PendingEvents.Empty();

    if (PlatformApplication.IsValid())
    {
        PlatformApplication->Shutdown();
        PlatformApplication.Reset();
    }

    bExitRequested = false;
}