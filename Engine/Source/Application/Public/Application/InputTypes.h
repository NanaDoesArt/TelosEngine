#pragma once
#include <cstdint>

// ==============================================================================
// Input vocabulary owned by the engine.
//
// Nothing here names SDL (or any other windowing library): the backend translates its own
// codes into these, and everything above the Application module (Surface, widgets, game
// code) only ever sees these. Replacing the backend changes one translation table.
// ==============================================================================

// A keyboard key. Letters, digits and function keys are contiguous so a backend can map them
// by arithmetic; do not reorder those runs.
//
// Two notions of "which key" travel with a key event, and both use this enum:
//   - Key         what the key means under the user's layout (the key that types 'A');
//   - PhysicalKey where the key is on the keyboard (the key at the position of QWERTY 'A').
// UI shortcuts want the first, WASD movement wants the second.
enum class EKey : uint16_t
{
    Unknown = 0,

    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,

    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,

    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,

    Escape, Enter, Tab, Space, Backspace, Delete, Insert,
    Home, End, PageUp, PageDown,
    Left, Right, Up, Down,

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

enum class EMouseButton : uint8_t
{
    Left,
    Right,
    Middle,
    Back,      // the first side button
    Forward,   // the second side button
    Count
};

// Which modifier keys were held when an event happened. A bit set, so combine with | and test
// with HasModifier().
enum class EKeyModifier : uint8_t
{
    None     = 0,
    Shift    = 1 << 0,
    Control  = 1 << 1,
    Alt      = 1 << 2,
    Super    = 1 << 3,   // Windows key / Command
    CapsLock = 1 << 4,
    NumLock  = 1 << 5
};

constexpr EKeyModifier operator|(EKeyModifier Left, EKeyModifier Right)
{
    return static_cast<EKeyModifier>(static_cast<uint8_t>(Left) | static_cast<uint8_t>(Right));
}

constexpr EKeyModifier& operator|=(EKeyModifier& Left, EKeyModifier Right)
{
    Left = Left | Right;
    return Left;
}

constexpr bool HasModifier(EKeyModifier Set, EKeyModifier Flag)
{
    return (static_cast<uint8_t>(Set) & static_cast<uint8_t>(Flag)) != 0;
}

// The mouse pointer's appearance. The widget system asks for one of these by meaning; the
// backend decides what the OS draws for it.
enum class ECursorType : uint8_t
{
    Default,
    Text,
    Pointer,              // the hand over a clickable thing
    Crosshair,
    Move,
    ResizeAll,
    ResizeHorizontal,
    ResizeVertical,
    ResizeDiagonalNESW,
    ResizeDiagonalNWSE,
    Wait,
    NotAllowed,
    Count
};