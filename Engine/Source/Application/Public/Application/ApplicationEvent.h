#pragma once
#include "Application/InputTypes.h"
#include "Containers/String.h"
#include <cstdint>

#include "InputTypes.h"

// Identifies a window across the OS boundary. Assigned by the backend, never reused while the
// window is alive, and 0 never names a window (events that belong to no window carry it).
using FWindowId = uint32_t;
inline constexpr FWindowId InvalidWindowId = 0;

enum class EPointerDeviceType : uint8_t
{
    Mouse,
    Touch,
    Pen
};

enum class EApplicationEventType : uint8_t
{
    None,

    // The process, not a window: the OS asked the application to quit.
    QuitRequested,

    // Window state.
    WindowCloseRequested,
    WindowResized,
    WindowScaleChanged,
    WindowFocusChanged,
    WindowMinimized,
    WindowMaximized,
    WindowRestored,
    WindowMoved,
    WindowFullscreenChanged,
    MouseEntered,
    MouseLeft,

    // Keyboard.
    KeyDown,
    KeyUp,
    TextInput,      // finished text, UTF-8: what a text field should insert
    TextEditing,    // IME composition in progress, UTF-8: shown, not yet committed

    // Mouse.
    MouseMove,
    MouseButtonDown,
    MouseButtonUp,
    MouseWheel,

    // Non-mouse pointer devices. Mouse keeps its established event vocabulary.
    PointerMove,
    PointerButtonDown,
    PointerButtonUp,
    PointerLeave,
    PointerCancel
};

// ==============================================================================
// One platform-agnostic event, as the backend hands it to the engine.
//
// A flat struct with a type tag rather than a hierarchy: events are copied into a queue and
// routed by value, and the set of fields is small. Only the fields that belong to Type are
// meaningful; the rest stay at their defaults. The Make...() helpers set exactly the right
// ones, and they are what tests and scripted input use to drive the engine without an OS.
//
// Coordinates are in window coordinates (screen points), not pixels. Multiply by the
// window's pixel density to get framebuffer pixels.
// ==============================================================================
struct FApplicationEvent
{
    EApplicationEventType Type = EApplicationEventType::None;
    FWindowId WindowId = InvalidWindowId;
    EKeyModifier Modifiers = EKeyModifier::None;

    // WindowResized / WindowScaleChanged: the window's state after the change.
    int32_t Width = 0;                // window size, screen coordinates
    int32_t Height = 0;
    int32_t FramebufferWidth = 0;     // drawable size, pixels
    int32_t FramebufferHeight = 0;
    float PixelDensity = 1.0f;        // framebuffer pixels per window coordinate
    float ContentScale = 1.0f;        // the OS display scale: what UI should scale by

    // WindowFocusChanged.
    bool bFocused = false;
    int32_t PositionX = 0;           // WindowMoved, screen coordinates
    int32_t PositionY = 0;
    bool bFullscreen = false;        // WindowFullscreenChanged

    // KeyDown / KeyUp.
    EKey Key = EKey::Unknown;
    EKey PhysicalKey = EKey::Unknown;
    bool bRepeat = false;

    // TextInput / TextEditing, UTF-8. For TextEditing, TextStart/TextLength select the part
    // of the composition the IME is currently converting.
    FString Text;
    int32_t TextStart = 0;
    int32_t TextLength = 0;

    // MouseMove / MouseButtonDown / MouseButtonUp / MouseWheel.
    float MouseX = 0.0f;
    float MouseY = 0.0f;
    float DeltaX = 0.0f;
    float DeltaY = 0.0f;
    EMouseButton Button = EMouseButton::Left;
    int32_t ClickCount = 0;
    float WheelX = 0.0f;              // positive: right
    float WheelY = 0.0f;              // positive: away from the user (scroll up)

    // Non-mouse pointer data. Identity is the pair (PointerDeviceId, PointerId)
    // within PointerDevice; coordinates use the same window-coordinate units as mouse.
    EPointerDeviceType PointerDevice = EPointerDeviceType::Mouse;
    uint64_t PointerDeviceId = 0;
    uint64_t PointerId = 0;
    uint32_t PointerButton = 0; // zero-based button slot; 0 is primary/contact
    float PointerX = 0.0f;
    float PointerY = 0.0f;
    float PointerDeltaX = 0.0f;
    float PointerDeltaY = 0.0f;
    float PointerPressure = 0.0f;
    float PointerTiltX = 0.0f;
    float PointerTiltY = 0.0f;
    float PointerRotation = 0.0f;
    bool bPointerInContact = false;
    bool bPointerEraser = false;

    bool IsKeyboard() const
    {
        return Type == EApplicationEventType::KeyDown || Type == EApplicationEventType::KeyUp ||
               Type == EApplicationEventType::TextInput || Type == EApplicationEventType::TextEditing;
    }

    bool IsMouse() const
    {
        return Type == EApplicationEventType::MouseEntered || Type == EApplicationEventType::MouseLeft
            || Type == EApplicationEventType::MouseMove || Type == EApplicationEventType::MouseButtonDown ||
               Type == EApplicationEventType::MouseButtonUp || Type == EApplicationEventType::MouseWheel;
    }

    bool IsNonMousePointer() const
    {
        return Type == EApplicationEventType::PointerMove
            || Type == EApplicationEventType::PointerButtonDown
            || Type == EApplicationEventType::PointerButtonUp
            || Type == EApplicationEventType::PointerLeave
            || Type == EApplicationEventType::PointerCancel;
    }

    bool IsPointer() const { return IsMouse() || IsNonMousePointer(); }

    // Convenience overload for injected events where the caller only knows
    // the logical key. PhysicalKey remains Unknown rather than pretending
    // that the logical key identifies a physical keyboard position.
    static FApplicationEvent MakeKey(
        FWindowId Window,
        bool bDown,
        EKey Key,
        EKeyModifier Modifiers = EKeyModifier::None)
    {
        return MakeKey(
            Window,
            bDown,
            Key,
            EKey::Unknown,
            Modifiers);
    }

    // Full overload for platform backends that know both key identities.
    static FApplicationEvent MakeKey(
        FWindowId Window,
        bool bDown,
        EKey Key,
        EKey PhysicalKey,
        EKeyModifier Modifiers = EKeyModifier::None)
    {
        FApplicationEvent Event;
        Event.Type = bDown
            ? EApplicationEventType::KeyDown
            : EApplicationEventType::KeyUp;
        Event.WindowId = Window;
        Event.Key = Key;
        Event.PhysicalKey = PhysicalKey;
        Event.Modifiers = Modifiers;
        return Event;
    }

    static FApplicationEvent MakeText(FWindowId Window, const char* Utf8)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::TextInput;
        Event.WindowId = Window;
        Event.Text = Utf8;
        return Event;
    }

    static FApplicationEvent MakeMouseMove(FWindowId Window, float X, float Y, float DeltaX = 0.0f, float DeltaY = 0.0f, float PixelDensity = 1.0f)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::MouseMove;
        Event.WindowId = Window;
        Event.MouseX = X;
        Event.MouseY = Y;
        Event.DeltaX = DeltaX;
        Event.DeltaY = DeltaY;
        Event.PixelDensity = PixelDensity;
        return Event;
    }

    static FApplicationEvent MakeMouseButton(
        FWindowId Window, bool bDown, EMouseButton Button, float X, float Y, int32_t ClickCount = 1, float PixelDensity = 1.0f)
    {
        FApplicationEvent Event;
        Event.Type = bDown ? EApplicationEventType::MouseButtonDown : EApplicationEventType::MouseButtonUp;
        Event.WindowId = Window;
        Event.Button = Button;
        Event.MouseX = X;
        Event.MouseY = Y;
        Event.ClickCount = ClickCount;
        Event.PixelDensity = PixelDensity;
        return Event;
    }

    static FApplicationEvent MakeMouseWheel(FWindowId Window, float WheelX, float WheelY, float X = 0.0f, float Y = 0.0f, float PixelDensity = 1.0f)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::MouseWheel;
        Event.WindowId = Window;
        Event.WheelX = WheelX;
        Event.WheelY = WheelY;
        Event.MouseX = X;
        Event.MouseY = Y;
        Event.PixelDensity = PixelDensity;
        return Event;
    }

    static FApplicationEvent MakePointer(
        FWindowId Window,
        EApplicationEventType EventType,
        EPointerDeviceType Device,
        uint64_t DeviceId,
        uint64_t Pointer,
        float X,
        float Y,
        float DeltaX = 0.0f,
        float DeltaY = 0.0f,
        float Pressure = 0.0f,
        uint32_t Button = 0,
        bool bInContact = false,
        bool bEraser = false,
        float TiltX = 0.0f,
        float TiltY = 0.0f,
        float Rotation = 0.0f,
        float PixelDensity = 1.0f)
    {
        FApplicationEvent Event;
        Event.Type = EventType;
        Event.WindowId = Window;
        Event.PointerDevice = Device;
        Event.PointerDeviceId = DeviceId;
        Event.PointerId = Pointer;
        Event.PointerX = X;
        Event.PointerY = Y;
        Event.PointerDeltaX = DeltaX;
        Event.PointerDeltaY = DeltaY;
        Event.PointerPressure = Pressure;
        Event.PointerButton = Button;
        Event.bPointerInContact = bInContact;
        Event.bPointerEraser = bEraser;
        Event.PointerTiltX = TiltX;
        Event.PointerTiltY = TiltY;
        Event.PointerRotation = Rotation;
        Event.PixelDensity = PixelDensity;
        return Event;
    }

    static FApplicationEvent MakeResized(
        FWindowId Window, int32_t Width, int32_t Height, int32_t FramebufferWidth, int32_t FramebufferHeight,
        float PixelDensity = 1.0f, float ContentScale = 1.0f)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::WindowResized;
        Event.WindowId = Window;
        Event.Width = Width;
        Event.Height = Height;
        Event.FramebufferWidth = FramebufferWidth;
        Event.FramebufferHeight = FramebufferHeight;
        Event.PixelDensity = PixelDensity;
        Event.ContentScale = ContentScale;
        return Event;
    }
    
    static FApplicationEvent MakeScaleChanged(
    FWindowId Window,
    int32_t Width,
    int32_t Height,
    int32_t FramebufferWidth,
    int32_t FramebufferHeight,
    float PixelDensity = 1.0f,
    float ContentScale = 1.0f)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::WindowScaleChanged;
        Event.WindowId = Window;
        Event.Width = Width;
        Event.Height = Height;
        Event.FramebufferWidth = FramebufferWidth;
        Event.FramebufferHeight = FramebufferHeight;
        Event.PixelDensity = PixelDensity;
        Event.ContentScale = ContentScale;
        return Event;
    }

    static FApplicationEvent MakeMoved(FWindowId Window, int32_t X, int32_t Y)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::WindowMoved;
        Event.WindowId = Window;
        Event.PositionX = X;
        Event.PositionY = Y;
        return Event;
    }

    static FApplicationEvent MakeMaximized(FWindowId Window)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::WindowMaximized;
        Event.WindowId = Window;
        return Event;
    }

    static FApplicationEvent MakeFullscreenChanged(FWindowId Window, bool bFullscreen)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::WindowFullscreenChanged;
        Event.WindowId = Window;
        Event.bFullscreen = bFullscreen;
        return Event;
    }

    static FApplicationEvent MakeCloseRequested(FWindowId Window)
    {
        FApplicationEvent Event;
        Event.Type = EApplicationEventType::WindowCloseRequested;
        Event.WindowId = Window;
        return Event;
    }
};