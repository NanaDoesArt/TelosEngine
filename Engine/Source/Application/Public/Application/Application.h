#pragma once
#include "ApplicationAPI.h"
#include "Application/ApplicationEvent.h"
#include "Application/InputTypes.h"
#include "Application/Window.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Templates/SmartPointer.h"
#include "HAL/Platform.h"
#include "Platform/PlatformApplication.h"

class FPlatformApplication;

// ==============================================================================
// The engine's application layer: the one place that talks to the operating system.
//
// Owns the platform backend and every open window, and turns what the OS reports into
// engine events. It knows nothing about rendering, widgets or scenes: those live in the
// layers above and see only FWindow, FApplicationEvent and the engine's own input types.
//
//   - the backend is created on first use, so an executable that never opens a window (the
//     test runner, a command-line tool) never initialises SDL;
//   - events are queued, not delivered: PumpEvents() fills the queue in OS order and the
//     layer above drains it with DrainEvents(), so ordering is preserved and nothing runs
//     inside the OS callback;
//   - InjectEvent() puts an event on the same queue, which is how tests, replays and
//     scripted input drive the engine without a user.
//
// There is exactly one instance per process, and it lives in this module. Game code talks to
// it through Get(); it never owns or constructs one.
//
// The loop drives it in this order:
//
//     App.PumpEvents();            // OS events -> queue; may set the exit request
//     App.DrainEvents(Events);     // take them, route them
//     ... engine/game frame ...
//
// There is no Present(): the OS window is only a place for a renderer to attach to.
// ==============================================================================
class Application_API FApplication
{
public:
    static FApplication& Get();

    FApplication(const FApplication&) = delete;
    FApplication& operator=(const FApplication&) = delete;
    FApplication(FApplication&&) = delete;
    FApplication& operator=(FApplication&&) = delete;

    // Run without a display: windows exist and report sizes and events, but nothing is shown
    // and there is no native window to attach a renderer to. For tests, CI and dedicated
    // servers. Must be set before the first window is created; ignored afterwards.
    void SetHeadless(bool bHeadless);
    bool IsHeadless() const { return bHeadless; }

    // By default, closing a window requests process exit (the right policy for a single-window
    // game). A layer that owns a window hierarchy turns this off and decides for itself which
    // closes end the process.
    void SetAutoExitOnWindowClose(bool bAutoExit) { bAutoExitOnWindowClose = bAutoExit; }

    // Opens a window. Returns nullptr (and logs) when the platform cannot provide one.
    FWindow* CreateWindow(const FWindowDefinition& Definition = FWindowDefinition());

    // Removes and closes a window. Ignores null, and refuses a pointer it does not own.
    // Destroying a window does not request exit: only closing one does.
    void DestroyWindow(FWindow* Window);

    // The window with this id, or nullptr (it may already be destroyed: events can outlive it).
    FWindow* FindWindow(FWindowId Id) const;

    const TArray<FWindow*>& GetWindows() const { return Windows; }

    // Drains OS events into the event queue and updates exit state. No-op until the first
    // window exists.
    void PumpEvents();

    // Moves every queued event into Out, oldest first, and empties the queue. Out is
    // appended to, not cleared.
    void DrainEvents(TArray<FApplicationEvent>& Out);

    // Queues an event as if the OS had reported it. See the class comment.
    void InjectEvent(const FApplicationEvent& Event);

    // The system clipboard, as UTF-8. Empty when it holds no text (or without a backend).
    FString GetClipboardText();
    void SetClipboardText(const FString& Text);

    // The mouse pointer's appearance, applied to whichever window the pointer is over.
    void SetCursor(ECursorType Cursor);

    bool IsExitRequested() const { return bExitRequested; }

    // Same effect as closing a window, for code that decides the process should end.
    void RequestExit() { bExitRequested = true; }

    bool IsInitialized() const;

    int32 GetWindowCount() const { return Windows.Num(); }

    // Destroys every window and the platform backend. Called by the Application module on
    // unload; idempotent. The module's static FApplication is destroyed right after, which
    // calls this a second time as a no-op.
    void Shutdown();

private:
    FApplication();
    ~FApplication();

    bool EnsureInitialized();

    TUniquePtr<FPlatformApplication> PlatformApplication;
    TArray<FWindow*> Windows;
    TArray<FApplicationEvent> PendingEvents;
    bool bExitRequested = false;
    bool bHeadless = false;
    bool bAutoExitOnWindowClose = true;
};