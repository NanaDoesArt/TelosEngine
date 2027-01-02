#pragma once
#include "ApplicationAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/String.h"
#include "HAL/Platform.h"
#include "HAL/NativeWindowHandle.h"

class FPlatformApplication;
class FPlatformWindow;

// ==============================================================================
// Everything a caller may ask for when opening a window.
//
// Plain data: no behaviour, no platform types, no SDL. The backend reads it once when the
// window is created and keeps its own copy, so mutating a definition afterwards does nothing.
// ==============================================================================
struct FWindowDefinition
{
    // UTF-8. The game decides its own title; the engine never guesses it.
    FString Title = "Telos Engine";

    // Window size in screen coordinates, not pixels. On a high-DPI display the framebuffer is
    // larger; that difference is exactly why FWindow exposes both sizes.
    int32 Width = 1280;
    int32 Height = 720;

    bool bResizable = true;
    bool bVisible = true;
};

// ==============================================================================
// An engine window: the handle game code holds.
//
// It owns no OS object itself. FApplication owns the backend; the backend owns the OS window.
// The pair is destroyed only through FApplication::DestroyWindow(), which is why the
// destructor is private: a stray delete would leave FApplication with a dangling entry and
// orphan the OS window.
//
// A window never draws and never presents: the OS window is only a place for a renderer to
// attach a swap chain, through GetNativeWindowHandle().
// ==============================================================================
class Application_API FWindow
{
public:
    FWindow(const FWindow&) = delete;
    FWindow& operator=(const FWindow&) = delete;
    FWindow(FWindow&&) = delete;
    FWindow& operator=(FWindow&&) = delete;

    // The definition the window was created with. Title follows SetTitle(); Width/Height are
    // what was requested, not the current size: use GetSize() for the live value.
    const FWindowDefinition& GetDefinition() const { return Definition; }

    // The id events carry to say "this window". Valid for the window's lifetime.
    FWindowId GetId() const;

    // What a renderer needs to attach a swap chain: a plain description of the OS window
    // (HWND, NSWindow*, X11 Window + Display, wl_surface + wl_display). Kind is None for a
    // headless window.
    FNativeWindowHandle GetNativeWindowHandle() const;

    // The backend's own handle (an SDL_Window* today). Opaque on purpose: only code that
    // knows the backend may use it. Renderers use GetNativeWindowHandle() instead.
    void* GetNativeHandle() const;

    void SetTitle(const FString& Title);

    // Runtime window management. These operations must be called on the
    // platform window-owning thread. Size/position/fullscreen/state changes are
    // asynchronous requests on some window systems; observe events/getters for
    // the state the OS ultimately applies.
    bool SetSize(int32 Width, int32 Height);
    bool GetPosition(int32& OutX, int32& OutY) const;
    bool SetPosition(int32 X, int32 Y);
    bool SetResizable(bool bResizable);
    bool Focus();
    bool Minimize();
    bool Maximize();
    bool Restore();
    bool IsFocused() const;
    bool IsMinimized() const;
    bool IsMaximized() const;
    bool SetFullscreen(bool bFullscreen);
    bool IsFullscreen() const;

    // Window size in screen coordinates.
    void GetSize(int32& OutWidth, int32& OutHeight) const;

    // Drawable size in pixels. Differs from GetSize() under DPI scaling, and it is the size a
    // viewport or swap chain must use.
    void GetFramebufferSize(int32& OutWidth, int32& OutHeight) const;

    // Framebuffer pixels per window coordinate. Mouse positions arrive in window coordinates;
    // multiply by this to get pixels.
    float GetPixelDensity() const;

    // The OS display scale for this window (1.0 = 100%, 1.5 = 150%). What UI should scale by so
    // that things keep their physical size across monitors.
    float GetContentScale() const;

    void Show();
    void Hide();
    bool IsVisible() const;

    // True once the user (or the OS) asked to close the window. Callers only read it; what
    // closing means (exit, hide, destroy) is the layer above's decision.
    bool ShouldClose() const;

    // Asks the OS to close this window, exactly as clicking its close button would. The frame
    // that is running finishes; the close arrives as a WindowCloseRequested event.
    void RequestClose();
    void CancelCloseRequest();

    // Captures the pointer and provides relative motion deltas until disabled.
    bool SetRelativeMouseMode(bool bEnabled);
    bool IsRelativeMouseMode() const;

    // Text input. A text field turns this on while it has focus: it brings up the on-screen
    // keyboard where there is one, and routes IME composition to the application. While it is off,
    // typing produces KeyDown/KeyUp only, never TextInput.
    void SetTextInputActive(bool bActive);
    bool IsTextInputActive() const;

    // Where the caret is, in window coordinates, so the OS can place the IME candidate window next
    // to it. CursorOffset is the caret's offset inside the rectangle.
    void SetTextInputArea(int32 X, int32 Y, int32 Width, int32 Height, int32 CursorOffset);

private:
    friend class FApplication;

    FWindow(FPlatformApplication* InOwner, FPlatformWindow* InPlatformWindow, const FWindowDefinition& InDefinition);
    ~FWindow();

    FPlatformApplication* Owner = nullptr;
    FPlatformWindow* PlatformWindow = nullptr;
    FWindowDefinition Definition;
};