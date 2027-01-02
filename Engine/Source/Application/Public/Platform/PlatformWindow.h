#pragma once
#include "ApplicationAPI.h"
#include "HAL/NativeWindowHandle.h"
#include "Application/ApplicationEvent.h"
#include "HAL/Platform.h"

// ==============================================================================
// The OS window behind FWindow.
//
// This is the only platform-specific part of a window, and it is deliberately small: every
// method here has to be implemented by any backend (SDL today, native Win32 or Cocoa later).
// Anything that is not an OS operation (the window registry, exit policy, event queue)
// belongs to FApplication, not here.
//
// There is no drawing and no presenting here: a renderer attaches to the window through
// GetNativeWindowHandle() and owns its own swap chain.
//
// Ownership: FPlatformApplication::CreateWindow() returns one of these, and only the same
// backend may destroy it (FPlatformApplication::DestroyWindow()).
// ==============================================================================
class Application_API FPlatformWindow
{
public:
    virtual ~FPlatformWindow() = default;

    // The id events carry for this window.
    virtual FWindowId GetId() const = 0;

    // SDL_Window* / HWND / NSWindow*, depending on the backend. Opaque on purpose: only code
    // that knows the backend may use it.
    virtual void* GetNativeHandle() const = 0;

    // The same window described without naming the backend, for a renderer.
    virtual FNativeWindowHandle GetNativeWindowHandle() const = 0;

    virtual void SetTitle(const char* Title) = 0;

    // Runtime window management. Size and position changes are requests: callers
    // observe the resulting state through the normal window events and getters.
    virtual bool SetSize(int32 Width, int32 Height) = 0;
    virtual bool GetPosition(int32& OutX, int32& OutY) const = 0;
    virtual bool SetPosition(int32 X, int32 Y) = 0;
    virtual bool SetResizable(bool bResizable) = 0;
    virtual bool Focus() = 0;
    virtual bool Minimize() = 0;
    virtual bool Maximize() = 0;
    virtual bool Restore() = 0;
    virtual bool IsFocused() const = 0;
    virtual bool IsMinimized() const = 0;
    virtual bool IsMaximized() const = 0;
    virtual bool SetFullscreen(bool bFullscreen) = 0;
    virtual bool IsFullscreen() const = 0;

    // Window size in screen coordinates: what the title bar and window layout use.
    virtual void GetSize(int32& OutWidth, int32& OutHeight) const = 0;

    // Drawable size in pixels. Differs from GetSize() under DPI scaling, and it is the size a
    // viewport or swap chain must use.
    virtual void GetFramebufferSize(int32& OutWidth, int32& OutHeight) const = 0;

    // Framebuffer pixels per window coordinate.
    virtual float GetPixelDensity() const = 0;

    // The OS display scale for the window (1.0 = 100%).
    virtual float GetContentScale() const = 0;

    virtual void Show() = 0;
    virtual void Hide() = 0;
    virtual bool IsVisible() const = 0;

    virtual bool ShouldClose() const = 0;
    virtual void RequestClose() = 0;
    virtual void CancelCloseRequest() = 0;

    virtual bool SetRelativeMouseMode(bool bEnabled) = 0;
    virtual bool IsRelativeMouseMode() const = 0;

    virtual void SetTextInputActive(bool bActive) = 0;
    virtual bool IsTextInputActive() const = 0;
    virtual void SetTextInputArea(int32 X, int32 Y, int32 Width, int32 Height, int32 CursorOffset) = 0;
};