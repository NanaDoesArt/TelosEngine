#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/String.h"

#include <cstdint>

// Surface-owned input vocabulary. Surface translates platform/application events
// into this contract; SurfaceCore never depends on a windowing module.
enum class ESurfaceKey : uint16_t
{
    Unknown = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Escape, Enter, Tab, Space, Backspace, Delete, Insert,
    Home, End, PageUp, PageDown, Left, Right, Up, Down,
    LeftShift, RightShift, LeftControl, RightControl,
    LeftAlt, RightAlt, LeftSuper, RightSuper,
    CapsLock, NumLock, ScrollLock, PrintScreen, Pause, Menu,
    Minus, Equals, LeftBracket, RightBracket, Backslash,
    Semicolon, Apostrophe, Grave, Comma, Period, Slash,
    Numpad0, Numpad1, Numpad2, Numpad3, Numpad4,
    Numpad5, Numpad6, Numpad7, Numpad8, Numpad9,
    NumpadDivide, NumpadMultiply, NumpadMinus, NumpadPlus, NumpadEnter, NumpadPeriod,
    Count
};

enum class ESurfacePointerType : uint8_t
{
    Mouse,
    Touch,
    Pen
};

enum class ESurfaceMouseButton : uint8_t
{
    Left,
    Right,
    Middle,
    Back,
    Forward,
    Count
};

enum class ESurfaceInputModifier : uint8_t
{
    None     = 0,
    Shift    = 1 << 0,
    Control  = 1 << 1,
    Alt      = 1 << 2,
    Super    = 1 << 3,
    CapsLock = 1 << 4,
    NumLock  = 1 << 5
};

constexpr ESurfaceInputModifier operator|(
    ESurfaceInputModifier Left, ESurfaceInputModifier Right)
{
    return static_cast<ESurfaceInputModifier>(
        static_cast<uint8_t>(Left) | static_cast<uint8_t>(Right));
}

constexpr bool HasSurfaceModifier(
    ESurfaceInputModifier Set, ESurfaceInputModifier Flag)
{
    return (static_cast<uint8_t>(Set) & static_cast<uint8_t>(Flag)) != 0;
}

enum class ESurfaceInputEventType : uint8_t
{
    None,
    KeyDown,
    KeyUp,
    TextInput,
    TextEditing,
    PointerMove,
    PointerButtonDown,
    PointerButtonUp,
    PointerWheel,
    PointerLeave,
    PointerCancel,
    FocusChanged
};

// Normalized, platform-independent input delivered to a Surface context.
struct FSurfaceInputEvent
{
    ESurfaceInputEventType Type = ESurfaceInputEventType::None;
    ESurfaceInputModifier Modifiers = ESurfaceInputModifier::None;
    ESurfaceKey Key = ESurfaceKey::Unknown;
    ESurfaceKey PhysicalKey = ESurfaceKey::Unknown;
    ESurfaceMouseButton Button = ESurfaceMouseButton::Left;
    ESurfacePointerType PointerType = ESurfacePointerType::Mouse;
    uint64_t PointerDeviceId = 0;
    uint64_t PointerId = 0;
    uint32_t PointerButton = 0; // zero-based button slot; 0 is primary/contact
    float Pressure = 0.0f;
    float TiltX = 0.0f;
    float TiltY = 0.0f;
    float Rotation = 0.0f;
    bool bPointerInContact = false;
    bool bPointerEraser = false;
    bool bRepeat = false;
    bool bFocused = false;

    FString Text;
    int32_t TextStart = 0;
    int32_t TextLength = 0;

    float X = 0.0f;
    float Y = 0.0f;
    float DeltaX = 0.0f;
    float DeltaY = 0.0f;
    float WheelX = 0.0f;
    float WheelY = 0.0f;
    int32_t ClickCount = 0;
};
