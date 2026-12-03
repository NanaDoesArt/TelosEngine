#pragma once
#include <cstdint>

// ==============================================================================
// A native window, described without naming any platform or windowing library.
//
// The Application module fills one of these from whatever OS window it owns; the renderer
// reads it to attach a swap chain. It lives in Core so neither module has to depend on the
// other: Application knows nothing about rendering, and RenderCore knows nothing about SDL.
//
// The two fields are integers, not pointers, because an X11 Window is an integer and the
// others are pointers; carrying both as uintptr_t keeps one layout for every platform.
//
//   Kind      Window            Display
//   Win32     HWND              0
//   Cocoa     NSWindow*         0
//   X11       X11 Window        Display*
//   Wayland   wl_surface*       wl_display*
//
// Kind == None means there is nothing to attach to: a headless window (SDL's offscreen
// driver) or a platform the backend cannot describe. A renderer must then run without a
// swap chain.
// ==============================================================================
enum class ENativeWindowKind : uint8_t
{
    None,
    Win32,
    Cocoa,
    X11,
    Wayland
};

struct FNativeWindowHandle
{
    ENativeWindowKind Kind = ENativeWindowKind::None;
    uintptr_t Window = 0;
    uintptr_t Display = 0;

    bool IsValid() const { return Kind != ENativeWindowKind::None && Window != 0; }
};