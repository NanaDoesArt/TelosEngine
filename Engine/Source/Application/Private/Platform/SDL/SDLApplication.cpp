#include "Platform/SDL/SDLApplication.h"

#include "Platform/PlatformApplication.h"
#include "Platform/PlatformWindow.h"
#include "Application/Window.h"
#include "Logging/Log.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_pen.h>
#include <SDL3/SDL_touch.h>

#include <cstdint>

// -----------------------------------------------------------------------------
// Input translation
// -----------------------------------------------------------------------------

namespace
{
    EKey TranslateKey(SDL_Keycode Key)
    {
        if (Key >= SDLK_A && Key <= SDLK_Z)
        {
            return static_cast<EKey>(
                static_cast<uint16_t>(EKey::A) + (Key - SDLK_A));
        }

        if (Key >= SDLK_0 && Key <= SDLK_9)
        {
            return static_cast<EKey>(
                static_cast<uint16_t>(EKey::Num0) + (Key - SDLK_0));
        }

        if (Key >= SDLK_F1 && Key <= SDLK_F12)
        {
            return static_cast<EKey>(
                static_cast<uint16_t>(EKey::F1) + (Key - SDLK_F1));
        }

        switch (Key)
        {
        case SDLK_ESCAPE: return EKey::Escape;
        case SDLK_RETURN: return EKey::Enter;
        case SDLK_TAB: return EKey::Tab;
        case SDLK_SPACE: return EKey::Space;
        case SDLK_BACKSPACE: return EKey::Backspace;
        case SDLK_DELETE: return EKey::Delete;
        case SDLK_INSERT: return EKey::Insert;
        case SDLK_HOME: return EKey::Home;
        case SDLK_END: return EKey::End;
        case SDLK_PAGEUP: return EKey::PageUp;
        case SDLK_PAGEDOWN: return EKey::PageDown;
        case SDLK_LEFT: return EKey::Left;
        case SDLK_RIGHT: return EKey::Right;
        case SDLK_UP: return EKey::Up;
        case SDLK_DOWN: return EKey::Down;

        case SDLK_MINUS: return EKey::Minus;
        case SDLK_EQUALS: return EKey::Equals;
        case SDLK_LEFTBRACKET: return EKey::LeftBracket;
        case SDLK_RIGHTBRACKET: return EKey::RightBracket;
        case SDLK_BACKSLASH: return EKey::Backslash;
        case SDLK_SEMICOLON: return EKey::Semicolon;
        case SDLK_APOSTROPHE: return EKey::Apostrophe;
        case SDLK_GRAVE: return EKey::Grave;
        case SDLK_COMMA: return EKey::Comma;
        case SDLK_PERIOD: return EKey::Period;
        case SDLK_SLASH: return EKey::Slash;

        case SDLK_LSHIFT: return EKey::LeftShift;
        case SDLK_RSHIFT: return EKey::RightShift;
        case SDLK_LCTRL: return EKey::LeftControl;
        case SDLK_RCTRL: return EKey::RightControl;
        case SDLK_LALT: return EKey::LeftAlt;
        case SDLK_RALT: return EKey::RightAlt;
        case SDLK_LGUI: return EKey::LeftSuper;
        case SDLK_RGUI: return EKey::RightSuper;

        case SDLK_CAPSLOCK: return EKey::CapsLock;
        case SDLK_NUMLOCKCLEAR: return EKey::NumLock;
        case SDLK_SCROLLLOCK: return EKey::ScrollLock;
        case SDLK_PRINTSCREEN: return EKey::PrintScreen;
        case SDLK_PAUSE: return EKey::Pause;
        case SDLK_MENU: return EKey::Menu;

        case SDLK_KP_0: return EKey::Numpad0;
        case SDLK_KP_1: return EKey::Numpad1;
        case SDLK_KP_2: return EKey::Numpad2;
        case SDLK_KP_3: return EKey::Numpad3;
        case SDLK_KP_4: return EKey::Numpad4;
        case SDLK_KP_5: return EKey::Numpad5;
        case SDLK_KP_6: return EKey::Numpad6;
        case SDLK_KP_7: return EKey::Numpad7;
        case SDLK_KP_8: return EKey::Numpad8;
        case SDLK_KP_9: return EKey::Numpad9;
        case SDLK_KP_DIVIDE: return EKey::NumpadDivide;
        case SDLK_KP_MULTIPLY: return EKey::NumpadMultiply;
        case SDLK_KP_MINUS: return EKey::NumpadMinus;
        case SDLK_KP_PLUS: return EKey::NumpadPlus;
        case SDLK_KP_ENTER: return EKey::NumpadEnter;
        case SDLK_KP_PERIOD: return EKey::NumpadPeriod;

        default: return EKey::Unknown;
        }
    }

    EKey TranslatePhysicalKey(SDL_Scancode Key)
    {
        if (Key >= SDL_SCANCODE_A && Key <= SDL_SCANCODE_Z)
        {
            return static_cast<EKey>(
                static_cast<uint16_t>(EKey::A) +
                (Key - SDL_SCANCODE_A));
        }

        if (Key >= SDL_SCANCODE_1 && Key <= SDL_SCANCODE_9)
        {
            return static_cast<EKey>(
                static_cast<uint16_t>(EKey::Num1) +
                (Key - SDL_SCANCODE_1));
        }

        if (Key == SDL_SCANCODE_0)
        {
            return EKey::Num0;
        }

        if (Key >= SDL_SCANCODE_F1 && Key <= SDL_SCANCODE_F12)
        {
            return static_cast<EKey>(
                static_cast<uint16_t>(EKey::F1) +
                (Key - SDL_SCANCODE_F1));
        }

        // SDL keycodes and scancodes are deliberately different types.
        // Translate the common non-alphanumeric physical keys explicitly.
        switch (Key)
        {
        case SDL_SCANCODE_ESCAPE: return EKey::Escape;
        case SDL_SCANCODE_RETURN: return EKey::Enter;
        case SDL_SCANCODE_TAB: return EKey::Tab;
        case SDL_SCANCODE_SPACE: return EKey::Space;
        case SDL_SCANCODE_BACKSPACE: return EKey::Backspace;
        case SDL_SCANCODE_DELETE: return EKey::Delete;
        case SDL_SCANCODE_INSERT: return EKey::Insert;
        case SDL_SCANCODE_HOME: return EKey::Home;
        case SDL_SCANCODE_END: return EKey::End;
        case SDL_SCANCODE_PAGEUP: return EKey::PageUp;
        case SDL_SCANCODE_PAGEDOWN: return EKey::PageDown;
        case SDL_SCANCODE_LEFT: return EKey::Left;
        case SDL_SCANCODE_RIGHT: return EKey::Right;
        case SDL_SCANCODE_UP: return EKey::Up;
        case SDL_SCANCODE_DOWN: return EKey::Down;

        case SDL_SCANCODE_LSHIFT: return EKey::LeftShift;
        case SDL_SCANCODE_RSHIFT: return EKey::RightShift;
        case SDL_SCANCODE_LCTRL: return EKey::LeftControl;
        case SDL_SCANCODE_RCTRL: return EKey::RightControl;
        case SDL_SCANCODE_LALT: return EKey::LeftAlt;
        case SDL_SCANCODE_RALT: return EKey::RightAlt;
        case SDL_SCANCODE_LGUI: return EKey::LeftSuper;
        case SDL_SCANCODE_RGUI: return EKey::RightSuper;

        case SDL_SCANCODE_MINUS: return EKey::Minus;
        case SDL_SCANCODE_EQUALS: return EKey::Equals;
        case SDL_SCANCODE_LEFTBRACKET: return EKey::LeftBracket;
        case SDL_SCANCODE_RIGHTBRACKET: return EKey::RightBracket;
        case SDL_SCANCODE_BACKSLASH: return EKey::Backslash;
        case SDL_SCANCODE_SEMICOLON: return EKey::Semicolon;
        case SDL_SCANCODE_APOSTROPHE: return EKey::Apostrophe;
        case SDL_SCANCODE_GRAVE: return EKey::Grave;
        case SDL_SCANCODE_COMMA: return EKey::Comma;
        case SDL_SCANCODE_PERIOD: return EKey::Period;
        case SDL_SCANCODE_SLASH: return EKey::Slash;

        case SDL_SCANCODE_KP_0: return EKey::Numpad0;
        case SDL_SCANCODE_KP_1: return EKey::Numpad1;
        case SDL_SCANCODE_KP_2: return EKey::Numpad2;
        case SDL_SCANCODE_KP_3: return EKey::Numpad3;
        case SDL_SCANCODE_KP_4: return EKey::Numpad4;
        case SDL_SCANCODE_KP_5: return EKey::Numpad5;
        case SDL_SCANCODE_KP_6: return EKey::Numpad6;
        case SDL_SCANCODE_KP_7: return EKey::Numpad7;
        case SDL_SCANCODE_KP_8: return EKey::Numpad8;
        case SDL_SCANCODE_KP_9: return EKey::Numpad9;
        case SDL_SCANCODE_KP_DIVIDE: return EKey::NumpadDivide;
        case SDL_SCANCODE_KP_MULTIPLY: return EKey::NumpadMultiply;
        case SDL_SCANCODE_KP_MINUS: return EKey::NumpadMinus;
        case SDL_SCANCODE_KP_PLUS: return EKey::NumpadPlus;
        case SDL_SCANCODE_KP_ENTER: return EKey::NumpadEnter;
        case SDL_SCANCODE_KP_PERIOD: return EKey::NumpadPeriod;

        case SDL_SCANCODE_PRINTSCREEN: return EKey::PrintScreen;
        case SDL_SCANCODE_SCROLLLOCK: return EKey::ScrollLock;
        case SDL_SCANCODE_PAUSE: return EKey::Pause;
        case SDL_SCANCODE_APPLICATION: return EKey::Menu;

        default: return EKey::Unknown;
        }
    }

    EKeyModifier TranslateModifiers(SDL_Keymod Modifiers)
    {
        EKeyModifier Result = EKeyModifier::None;

        if (Modifiers & SDL_KMOD_SHIFT)
            Result |= EKeyModifier::Shift;
        if (Modifiers & SDL_KMOD_CTRL)
            Result |= EKeyModifier::Control;
        if (Modifiers & SDL_KMOD_ALT)
            Result |= EKeyModifier::Alt;
        if (Modifiers & SDL_KMOD_GUI)
            Result |= EKeyModifier::Super;
        if (Modifiers & SDL_KMOD_CAPS)
            Result |= EKeyModifier::CapsLock;
        if (Modifiers & SDL_KMOD_NUM)
            Result |= EKeyModifier::NumLock;

        return Result;
    }

    EMouseButton TranslateMouseButton(uint8_t Button)
    {
        switch (Button)
        {
        case SDL_BUTTON_LEFT: return EMouseButton::Left;
        case SDL_BUTTON_RIGHT: return EMouseButton::Right;
        case SDL_BUTTON_MIDDLE: return EMouseButton::Middle;
        case SDL_BUTTON_X1: return EMouseButton::Back;
        case SDL_BUTTON_X2: return EMouseButton::Forward;
        default: return EMouseButton::Count;
        }
    }

    SDL_SystemCursor TranslateCursor(ECursorType Cursor)
    {
        switch (Cursor)
        {
        case ECursorType::Text: return SDL_SYSTEM_CURSOR_TEXT;
        case ECursorType::Pointer: return SDL_SYSTEM_CURSOR_POINTER;
        case ECursorType::Crosshair: return SDL_SYSTEM_CURSOR_CROSSHAIR;
        case ECursorType::Move: return SDL_SYSTEM_CURSOR_MOVE;
        case ECursorType::ResizeAll: return SDL_SYSTEM_CURSOR_MOVE;
        case ECursorType::ResizeHorizontal: return SDL_SYSTEM_CURSOR_EW_RESIZE;
        case ECursorType::ResizeVertical: return SDL_SYSTEM_CURSOR_NS_RESIZE;
        case ECursorType::ResizeDiagonalNESW: return SDL_SYSTEM_CURSOR_NESW_RESIZE;
        case ECursorType::ResizeDiagonalNWSE: return SDL_SYSTEM_CURSOR_NWSE_RESIZE;
        case ECursorType::Wait: return SDL_SYSTEM_CURSOR_WAIT;
        case ECursorType::NotAllowed: return SDL_SYSTEM_CURSOR_NOT_ALLOWED;
        default: return SDL_SYSTEM_CURSOR_DEFAULT;
        }
    }
}

namespace
{
    class FSDLWindow final : public FPlatformWindow
    {
    public:
        FSDLWindow(
        SDL_Window* InWindow,
        FWindowId InId,
        SDL_WindowID InSDLWindowId,
        const FWindowDefinition& Definition,
        bool bInHeadless)
        : Window(InWindow)
        , Id(InId)
        , SDLId(InSDLWindowId)
        , bHeadless(bInHeadless)
        , bResizable(Definition.bResizable)
        {
            Width = Definition.Width;
            Height = Definition.Height;
            FramebufferWidth = Definition.Width;
            FramebufferHeight = Definition.Height;
        }
        ~FSDLWindow() override
        {
            if (Window)
            {
                SDL_DestroyWindow(Window);
                Window = nullptr;
            }
        }

        FWindowId GetId() const override
        {
            return Id;
        }

        SDL_WindowID GetSDLWindowId() const
        {
            return SDLId;
        }

        bool GetMousePosition(float& OutX, float& OutY) const
        {
            if (!Window || SDL_GetMouseFocus() != Window)
                return false;

            SDL_GetMouseState(&OutX, &OutY);
            return true;
        }

        void* GetNativeHandle() const override
        {
            return Window;
        }

        FNativeWindowHandle GetNativeWindowHandle() const override
        {
            FNativeWindowHandle Result;

            if (!Window || bHeadless)
            {
                return Result;
            }

            const SDL_PropertiesID Properties =
                SDL_GetWindowProperties(Window);

#if defined(SDL_PLATFORM_WIN32)
            Result.Kind = ENativeWindowKind::Win32;
            Result.Window = reinterpret_cast<uintptr_t>(
                SDL_GetPointerProperty(
                    Properties,
                    SDL_PROP_WINDOW_WIN32_HWND_POINTER,
                    nullptr));

#elif defined(SDL_PLATFORM_MACOS)
            Result.Kind = ENativeWindowKind::Cocoa;
            Result.Window = reinterpret_cast<uintptr_t>(
                SDL_GetPointerProperty(
                    Properties,
                    SDL_PROP_WINDOW_COCOA_WINDOW_POINTER,
                    nullptr));

#elif defined(SDL_PLATFORM_LINUX)
            void* WaylandSurface = SDL_GetPointerProperty(
                Properties,
                SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER,
                nullptr);

            void* WaylandDisplay = SDL_GetPointerProperty(
                Properties,
                SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER,
                nullptr);

            if (WaylandSurface && WaylandDisplay)
            {
                Result.Kind = ENativeWindowKind::Wayland;
                Result.Window = reinterpret_cast<uintptr_t>(WaylandSurface);
                Result.Display = reinterpret_cast<uintptr_t>(WaylandDisplay);
            }
            else
            {
                const uintptr_t X11Window = static_cast<uintptr_t>(
                    SDL_GetNumberProperty(
                        Properties,
                        SDL_PROP_WINDOW_X11_WINDOW_NUMBER,
                        0));

                void* X11Display = SDL_GetPointerProperty(
                    Properties,
                    SDL_PROP_WINDOW_X11_DISPLAY_POINTER,
                    nullptr);

                if (X11Window && X11Display)
                {
                    Result.Kind = ENativeWindowKind::X11;
                    Result.Window = X11Window;
                    Result.Display = reinterpret_cast<uintptr_t>(X11Display);
                }
            }
#endif

            if (!Result.IsValid())
            {
                return FNativeWindowHandle{};
            }

            return Result;
        }

        void SetTitle(const char* Title) override
        {
            if (Window)
            {
                SDL_SetWindowTitle(Window, Title ? Title : "");
            }
        }

        bool SetSize(int32 NewWidth, int32 NewHeight) override
        {
            if (NewWidth <= 0 || NewHeight <= 0)
                return false;

            if (!Window)
            {
                if (!bHeadless)
                    return false;
                Width = NewWidth;
                Height = NewHeight;
                FramebufferWidth = NewWidth;
                FramebufferHeight = NewHeight;
                return true;
            }

            if (!SDL_SetWindowSize(Window, NewWidth, NewHeight))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SDL] Failed to request window size {}x{}: {}",
                    NewWidth, NewHeight, SDL_GetError());
                return false;
            }
            return true;
        }

        bool GetPosition(int32& OutX, int32& OutY) const override
        {
            OutX = PositionX;
            OutY = PositionY;
            return Window ? SDL_GetWindowPosition(Window, &OutX, &OutY) : bHeadless;
        }

        bool SetPosition(int32 X, int32 Y) override
        {
            if (!Window)
            {
                if (!bHeadless)
                    return false;
                PositionX = X;
                PositionY = Y;
                return true;
            }

            if (!SDL_SetWindowPosition(Window, X, Y))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SDL] Failed to request window position {},{}: {}",
                    X, Y, SDL_GetError());
                return false;
            }
            return true;
        }

        bool SetResizable(bool bInResizable) override
        {
            if (!Window)
            {
                if (!bHeadless)
                    return false;
                bResizable = bInResizable;
                return true;
            }

            if (!SDL_SetWindowResizable(Window, bInResizable))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SDL] Failed to change window resizability: {}", SDL_GetError());
                return false;
            }
            bResizable = bInResizable;
            return true;
        }

        bool Focus() override
        {
            if (!Window)
                return false;
            if (!SDL_RaiseWindow(Window))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SDL] Failed to raise/focus window: {}", SDL_GetError());
                return false;
            }
            return true;
        }

        bool Minimize() override
        {
            if (!Window || !SDL_MinimizeWindow(Window))
            {
                if (Window)
                    TELOS_LOG(LogCore, Warning,
                        "[SDL] Failed to minimize window: {}", SDL_GetError());
                return false;
            }
            return true;
        }

        bool Maximize() override
        {
            if (!Window || !SDL_MaximizeWindow(Window))
            {
                if (Window)
                    TELOS_LOG(LogCore, Warning,
                        "[SDL] Failed to maximize window: {}", SDL_GetError());
                return false;
            }
            return true;
        }

        bool Restore() override
        {
            if (!Window || !SDL_RestoreWindow(Window))
            {
                if (Window)
                    TELOS_LOG(LogCore, Warning,
                        "[SDL] Failed to restore window: {}", SDL_GetError());
                return false;
            }
            return true;
        }

        bool IsFocused() const override
        {
            return Window
                && (SDL_GetWindowFlags(Window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        }

        bool IsMinimized() const override
        {
            return Window
                && (SDL_GetWindowFlags(Window) & SDL_WINDOW_MINIMIZED) != 0;
        }

        bool IsMaximized() const override
        {
            return Window
                && (SDL_GetWindowFlags(Window) & SDL_WINDOW_MAXIMIZED) != 0;
        }

        bool SetFullscreen(bool bFullscreen) override
        {
            if (!Window || !SDL_SetWindowFullscreen(Window, bFullscreen))
            {
                if (Window)
                    TELOS_LOG(LogCore, Warning,
                        "[SDL] Failed to {} fullscreen mode: {}",
                        bFullscreen ? "enter" : "leave", SDL_GetError());
                return false;
            }
            return true;
        }

        bool IsFullscreen() const override
        {
            return Window
                && (SDL_GetWindowFlags(Window) & SDL_WINDOW_FULLSCREEN) != 0;
        }

        void GetSize(int32& OutWidth, int32& OutHeight) const override
        {
            OutWidth = Width;
            OutHeight = Height;

            if (Window)
            {
                SDL_GetWindowSize(Window, &OutWidth, &OutHeight);
            }
        }

        void GetFramebufferSize(
            int32& OutWidth,
            int32& OutHeight) const override
        {
            OutWidth = FramebufferWidth;
            OutHeight = FramebufferHeight;

            if (Window)
            {
                SDL_GetWindowSizeInPixels(
                    Window,
                    &OutWidth,
                    &OutHeight);
            }
        }

        float GetPixelDensity() const override
        {
            return Window ? SDL_GetWindowPixelDensity(Window) : 1.0f;
        }

        float GetContentScale() const override
        {
            return Window ? SDL_GetWindowDisplayScale(Window) : 1.0f;
        }

        void Show() override
        {
            if (Window)
            {
                SDL_ShowWindow(Window);
            }

            bVisible = true;
        }

        void Hide() override
        {
            if (Window)
            {
                SDL_HideWindow(Window);
            }

            bVisible = false;
        }

        bool IsVisible() const override
        {
            return Window ? (SDL_GetWindowFlags(Window) & SDL_WINDOW_HIDDEN) == 0
                          : bVisible;
        }

        bool ShouldClose() const override
        {
            return bShouldClose;
        }

        void RequestClose() override
        {
            bShouldClose = true;
        }

        void CancelCloseRequest() override
        {
            bShouldClose = false;
        }

        bool SetRelativeMouseMode(bool bEnabled) override
        {
            if (!Window || bHeadless) return false;
            if (!SDL_SetWindowRelativeMouseMode(Window, bEnabled))
            {
                TELOS_LOG(LogCore, Warning, "[SDL] Failed to {} relative mouse mode: {}", bEnabled ? "enable" : "disable", SDL_GetError());
                return false;
            }
            return true;
        }

        bool IsRelativeMouseMode() const override
        {
            return Window && SDL_GetWindowRelativeMouseMode(Window);
        }

        void SetTextInputActive(bool bActive) override
        {
            if (!Window)
            {
                bTextInputActive = bActive;
                return;
            }

            if (bActive)
            {
                SDL_StartTextInput(Window);
            }
            else
            {
                SDL_StopTextInput(Window);
            }

            bTextInputActive = bActive;
        }

        bool IsTextInputActive() const override
        {
            return bTextInputActive;
        }

        void SetTextInputArea(
            int32 X,
            int32 Y,
            int32 WidthValue,
            int32 HeightValue,
            int32 CursorOffset) override
        {
            if (!Window)
            {
                return;
            }

            SDL_Rect Area{
                X,
                Y,
                WidthValue,
                HeightValue
            };

            SDL_SetTextInputArea(Window, &Area, CursorOffset);
        }

        void SetCloseRequested()
        {
            bShouldClose = true;
        }

        void RefreshMetrics()
        {
            if (!Window)
            {
                return;
            }

            SDL_GetWindowSize(Window, &Width, &Height);
            SDL_GetWindowSizeInPixels(
                Window,
                &FramebufferWidth,
                &FramebufferHeight);
        }

        void SetMetrics(int32 NewWidth, int32 NewHeight)
        {
            Width = NewWidth;
            Height = NewHeight;
            RefreshMetrics();
        }

    private:
        SDL_Window* Window = nullptr;

        FWindowId Id = InvalidWindowId;
        SDL_WindowID SDLId = 0;

        int32 Width = 0;
        int32 Height = 0;
        int32 FramebufferWidth = 0;
        int32 FramebufferHeight = 0;
        int32 PositionX = 0;
        int32 PositionY = 0;

        bool bHeadless = false;
        bool bVisible = false;
        bool bResizable = true;
        bool bShouldClose = false;
        bool bTextInputActive = false;
    };

    class FSDLApplication final : public FPlatformApplication
    {
    public:
        ~FSDLApplication() override
        {
            Shutdown();
        }

        bool Initialize(bool bHeadless) override
        {
            if (bInitialized)
            {
                return true;
            }

            bHeadlessMode = bHeadless;

            const SDL_InitFlags Flags = bHeadless
                ? SDL_INIT_EVENTS
                : static_cast<SDL_InitFlags>(SDL_INIT_VIDEO | SDL_INIT_EVENTS);

            if (!SDL_InitSubSystem(Flags))
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[SDL] Initialization failed: {}",
                    SDL_GetError());

                return false;
            }

            InitializedSubsystems = Flags;
            bInitialized = true;

            return true;
        }

        void Shutdown() override
        {
            if (!bInitialized)
            {
                return;
            }

            // Windows must be destroyed before SDL shuts down.
            for (FSDLWindow* Window : Windows)
            {
                delete Window;
            }

            Windows.Empty();

            if (CurrentCursor)
            {
                SDL_DestroyCursor(CurrentCursor);
                CurrentCursor = nullptr;
            }

            SDL_QuitSubSystem(InitializedSubsystems);

            InitializedSubsystems = 0;
            bInitialized = false;
            bHeadlessMode = false;
        }

        FPlatformWindow* CreateWindow(
    const FWindowDefinition& Definition) override
        {
            if (!bInitialized)
            {
                return nullptr;
            }

            const FWindowId Id = AllocateWindowId();

            if (Id == InvalidWindowId)
            {
                return nullptr;
            }

            SDL_Window* NativeWindow = nullptr;
            SDL_WindowID SDLId = 0;

            if (!bHeadlessMode)
            {
                // The platform layer creates API-neutral native windows. OpenGL/Vulkan/
                // Metal context and surface setup belongs to the selected RHI backend.
                SDL_WindowFlags Flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;

                if (Definition.bResizable)
                {
                    Flags |= SDL_WINDOW_RESIZABLE;
                }

                if (!Definition.bVisible)
                {
                    Flags |= SDL_WINDOW_HIDDEN;
                }

                NativeWindow = SDL_CreateWindow(
                    Definition.Title.CStr(),
                    Definition.Width,
                    Definition.Height,
                    Flags);

                if (!NativeWindow)
                {
                    TELOS_LOG(
                        LogCore,
                        Error,
                        "[SDL] Window creation failed: {}",
                        SDL_GetError());

                    return nullptr;
                }

                SDLId = SDL_GetWindowID(NativeWindow);
            }

            FSDLWindow* Result = new FSDLWindow(
                NativeWindow,
                Id,
                SDLId,
                Definition,
                bHeadlessMode);

            Result->RefreshMetrics();
            Windows.Add(Result);

            return Result;
        }

        void DestroyWindow(FPlatformWindow* Window) override
        {
            if (!Window)
            {
                return;
            }

            FSDLWindow* SDLWindow = static_cast<FSDLWindow*>(Window);

            if (!Windows.Remove(SDLWindow))
            {
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[SDL] Attempted to destroy a window not owned by this backend.");
                return;
            }

            const SDL_WindowID SDLId = SDLWindow->GetSDLWindowId();
            for (int32 Index = PenStates.Num() - 1; Index >= 0; --Index)
                if (PenStates[Index].SDLWindowId == SDLId)
                    PenStates.RemoveAt(Index);

            delete SDLWindow;
        }

        void PumpMessages(
            TArray<FApplicationEvent>& OutEvents) override
        {
            if (!bInitialized || bHeadlessMode)
            {
                return;
            }

            SDL_Event Event;

            while (SDL_PollEvent(&Event))
            {
                TranslateEvent(Event, OutEvents);
            }
        }

        FString GetClipboardText() override
        {
            if (!bInitialized || bHeadlessMode)
            {
                return FString();
            }

            char* Text = SDL_GetClipboardText();

            if (!Text)
            {
                return FString();
            }

            FString Result(Text);
            SDL_free(Text);

            return Result;
        }

        void SetClipboardText(const char* Text) override
        {
            if (bInitialized && !bHeadlessMode)
            {
                SDL_SetClipboardText(Text ? Text : "");
            }
        }

        void SetCursor(ECursorType Cursor) override
        {
            if (!bInitialized || bHeadlessMode)
            {
                return;
            }

            SDL_Cursor* NewCursor =
                SDL_CreateSystemCursor(TranslateCursor(Cursor));

            if (!NewCursor)
            {
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[SDL] Failed to create cursor: {}",
                    SDL_GetError());
                return;
            }

            SDL_SetCursor(NewCursor);

            if (CurrentCursor)
            {
                SDL_DestroyCursor(CurrentCursor);
            }

            CurrentCursor = NewCursor;
        }

    private:
        struct FSDLPenState
        {
            SDL_PenID Id = 0;
            SDL_WindowID SDLWindowId = 0;
            float X = 0.0f;
            float Y = 0.0f;
            float Pressure = 0.0f;
            float TiltX = 0.0f;
            float TiltY = 0.0f;
            float Rotation = 0.0f;
            bool bInContact = false;
            bool bEraser = false;
        };

        FSDLPenState& FindOrAddPenState(SDL_PenID Id)
        {
            for (FSDLPenState& State : PenStates)
                if (State.Id == Id)
                    return State;

            FSDLPenState State;
            State.Id = Id;
            PenStates.Add(State);
            return PenStates[PenStates.Num() - 1];
        }

        void AddPenPointerEvent(
            FSDLPenState& State,
            FSDLWindow& Window,
            EApplicationEventType Type,
            uint32_t Button,
            TArray<FApplicationEvent>& OutEvents,
            float DeltaX = 0.0f,
            float DeltaY = 0.0f)
        {
            OutEvents.Add(FApplicationEvent::MakePointer(
                Window.GetId(),
                Type,
                EPointerDeviceType::Pen,
                static_cast<uint64_t>(State.Id),
                0,
                State.X,
                State.Y,
                DeltaX,
                DeltaY,
                State.Pressure,
                Button,
                State.bInContact,
                State.bEraser,
                State.TiltX,
                State.TiltY,
                State.Rotation,
                Window.GetPixelDensity()));
        }

        FSDLWindow* FindSDLWindow(SDL_WindowID Id) const
        {
            for (FSDLWindow* Window : Windows)
            {
                if (Window && Window->GetSDLWindowId() == Id)
                {
                    return Window;
                }
            }

            return nullptr;
        }

        FWindowId GetEngineWindowId(SDL_WindowID SDLId) const
        {
            FSDLWindow* Window = FindSDLWindow(SDLId);
            return Window ? Window->GetId() : InvalidWindowId;
        }

        void AddWindowMetricsEvent(
            FSDLWindow* Window,
            TArray<FApplicationEvent>& OutEvents)
        {
            if (!Window)
            {
                return;
            }

            Window->RefreshMetrics();

            int32 Width = 0;
            int32 Height = 0;
            int32 FramebufferWidth = 0;
            int32 FramebufferHeight = 0;

            Window->GetSize(Width, Height);
            Window->GetFramebufferSize(
                FramebufferWidth,
                FramebufferHeight);

            OutEvents.Add(FApplicationEvent::MakeResized(
                Window->GetId(),
                Width,
                Height,
                FramebufferWidth,
                FramebufferHeight,
                Window->GetPixelDensity(),
                Window->GetContentScale()));
        }

        void AddWindowScaleEvent(
    FSDLWindow* Window,
    TArray<FApplicationEvent>& OutEvents)
        {
            if (!Window)
            {
                return;
            }

            Window->RefreshMetrics();

            int32 Width = 0;
            int32 Height = 0;
            int32 FramebufferWidth = 0;
            int32 FramebufferHeight = 0;

            Window->GetSize(Width, Height);
            Window->GetFramebufferSize(
                FramebufferWidth,
                FramebufferHeight);

            OutEvents.Add(FApplicationEvent::MakeScaleChanged(
                Window->GetId(),
                Width,
                Height,
                FramebufferWidth,
                FramebufferHeight,
                Window->GetPixelDensity(),
                Window->GetContentScale()));
        }

        void TranslateEvent(
            const SDL_Event& Event,
            TArray<FApplicationEvent>& OutEvents)
        {
            switch (Event.type)
            {
            case SDL_EVENT_QUIT:
            {
                FApplicationEvent Output;
                Output.Type = EApplicationEventType::QuitRequested;
                OutEvents.Add(Output);
                break;
            }

            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            {
                FSDLWindow* Window =
                    FindSDLWindow(Event.window.windowID);

                if (Window)
                {
                    Window->SetCloseRequested();
                    OutEvents.Add(
                        FApplicationEvent::MakeCloseRequested(
                            Window->GetId()));
                }
                break;
            }

            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                {
                    AddWindowMetricsEvent(
                        FindSDLWindow(Event.window.windowID),
                        OutEvents);
                    break;
                }

            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                {
                    AddWindowScaleEvent(
                        FindSDLWindow(Event.window.windowID),
                        OutEvents);
                    break;
                }

            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
            {
                const FWindowId WindowId = GetEngineWindowId(Event.window.windowID);
                if (WindowId == InvalidWindowId) break;

                FApplicationEvent Output;
                Output.Type = EApplicationEventType::WindowFocusChanged;
                Output.WindowId = WindowId;
                Output.bFocused =
                    Event.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
                OutEvents.Add(Output);
                break;
            }

            case SDL_EVENT_WINDOW_MOVED:
            {
                FSDLWindow* Window = FindSDLWindow(Event.window.windowID);
                if (!Window) break;

                int32 X = 0;
                int32 Y = 0;
                if (Window->GetPosition(X, Y))
                    OutEvents.Add(FApplicationEvent::MakeMoved(Window->GetId(), X, Y));
                break;
            }

            case SDL_EVENT_WINDOW_MAXIMIZED:
            {
                const FWindowId WindowId = GetEngineWindowId(Event.window.windowID);
                if (WindowId != InvalidWindowId)
                    OutEvents.Add(FApplicationEvent::MakeMaximized(WindowId));
                break;
            }

            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
            {
                const FWindowId WindowId = GetEngineWindowId(Event.window.windowID);
                if (WindowId != InvalidWindowId)
                {
                    OutEvents.Add(FApplicationEvent::MakeFullscreenChanged(
                        WindowId,
                        Event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN));
                }
                break;
            }

            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_RESTORED:
            {
                const FWindowId WindowId = GetEngineWindowId(Event.window.windowID);
                if (WindowId == InvalidWindowId) break;

                FApplicationEvent Output;
                Output.Type = Event.type == SDL_EVENT_WINDOW_MINIMIZED
                    ? EApplicationEventType::WindowMinimized
                    : EApplicationEventType::WindowRestored;
                Output.WindowId = WindowId;
                OutEvents.Add(Output);
                break;
            }

            case SDL_EVENT_WINDOW_MOUSE_ENTER:
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            {
                FSDLWindow* Window = FindSDLWindow(Event.window.windowID);
                if (!Window) break;

                FApplicationEvent Output;
                Output.Type = Event.type == SDL_EVENT_WINDOW_MOUSE_ENTER
                    ? EApplicationEventType::MouseEntered
                    : EApplicationEventType::MouseLeft;
                Output.WindowId = Window->GetId();
                Output.PixelDensity = Window->GetPixelDensity();
                if (Output.Type == EApplicationEventType::MouseEntered)
                    Window->GetMousePosition(Output.MouseX, Output.MouseY);
                OutEvents.Add(Output);
                break;
            }

            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
            {
                const FWindowId WindowId = GetEngineWindowId(Event.key.windowID);
                if (WindowId == InvalidWindowId) break;

                FApplicationEvent Output;
                Output.Type = Event.type == SDL_EVENT_KEY_DOWN
                    ? EApplicationEventType::KeyDown
                    : EApplicationEventType::KeyUp;

                Output.WindowId = WindowId;
                Output.Key = TranslateKey(Event.key.key);
                Output.PhysicalKey =
                    TranslatePhysicalKey(Event.key.scancode);
                Output.Modifiers =
                    TranslateModifiers(Event.key.mod);
                Output.bRepeat = Event.key.repeat;

                OutEvents.Add(Output);
                break;
            }

            case SDL_EVENT_TEXT_INPUT:
            {
                const FWindowId WindowId = GetEngineWindowId(Event.text.windowID);
                if (WindowId == InvalidWindowId) break;

                FApplicationEvent Output;
                Output.Type = EApplicationEventType::TextInput;
                Output.WindowId = WindowId;
                Output.Text = Event.text.text;
                OutEvents.Add(Output);
                break;
            }

            case SDL_EVENT_TEXT_EDITING:
            {
                const FWindowId WindowId = GetEngineWindowId(Event.edit.windowID);
                if (WindowId == InvalidWindowId) break;

                FApplicationEvent Output;
                Output.Type = EApplicationEventType::TextEditing;
                Output.WindowId = WindowId;
                Output.Text = Event.edit.text;
                Output.TextStart = Event.edit.start;
                Output.TextLength = Event.edit.length;
                OutEvents.Add(Output);
                break;
            }

            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_CANCELED:
            {
                FSDLWindow* Window = FindSDLWindow(Event.tfinger.windowID);
                if (!Window) break;

                int32 Width = 0;
                int32 Height = 0;
                Window->GetSize(Width, Height);
                const bool bDown = Event.type == SDL_EVENT_FINGER_DOWN;
                const bool bUp = Event.type == SDL_EVENT_FINGER_UP;
                const bool bCancelled = Event.type == SDL_EVENT_FINGER_CANCELED;
                const EApplicationEventType PointerEventType = bCancelled
                    ? EApplicationEventType::PointerCancel
                    : (bDown ? EApplicationEventType::PointerButtonDown
                        : (bUp ? EApplicationEventType::PointerButtonUp
                            : EApplicationEventType::PointerMove));

                OutEvents.Add(FApplicationEvent::MakePointer(
                    Window->GetId(),
                    PointerEventType,
                    EPointerDeviceType::Touch,
                    static_cast<uint64_t>(Event.tfinger.touchID),
                    static_cast<uint64_t>(Event.tfinger.fingerID),
                    Event.tfinger.x * static_cast<float>(Width),
                    Event.tfinger.y * static_cast<float>(Height),
                    Event.tfinger.dx * static_cast<float>(Width),
                    Event.tfinger.dy * static_cast<float>(Height),
                    Event.tfinger.pressure,
                    0,
                    !bUp && !bCancelled,
                    false,
                    0.0f,
                    0.0f,
                    0.0f,
                    Window->GetPixelDensity()));
                break;
            }

            case SDL_EVENT_PEN_MOTION:
            {
                FSDLWindow* Window = FindSDLWindow(Event.pmotion.windowID);
                if (!Window) break;

                FSDLPenState& State = FindOrAddPenState(Event.pmotion.which);
                State.SDLWindowId = Event.pmotion.windowID;
                State.X = Event.pmotion.x;
                State.Y = Event.pmotion.y;
                State.bInContact = (Event.pmotion.pen_state & SDL_PEN_INPUT_DOWN) != 0;
                State.bEraser = (Event.pmotion.pen_state & SDL_PEN_INPUT_ERASER_TIP) != 0;
                AddPenPointerEvent(
                    State, *Window, EApplicationEventType::PointerMove,
                    0, OutEvents);
                break;
            }

            case SDL_EVENT_PEN_DOWN:
            case SDL_EVENT_PEN_UP:
            {
                FSDLWindow* Window = FindSDLWindow(Event.ptouch.windowID);
                if (!Window) break;

                FSDLPenState& State = FindOrAddPenState(Event.ptouch.which);
                State.SDLWindowId = Event.ptouch.windowID;
                State.X = Event.ptouch.x;
                State.Y = Event.ptouch.y;
                State.bInContact = Event.ptouch.down;
                State.bEraser = Event.ptouch.eraser
                    || (Event.ptouch.pen_state & SDL_PEN_INPUT_ERASER_TIP) != 0;
                AddPenPointerEvent(
                    State, *Window,
                    Event.ptouch.down
                        ? EApplicationEventType::PointerButtonDown
                        : EApplicationEventType::PointerButtonUp,
                    0, OutEvents);
                break;
            }

            case SDL_EVENT_PEN_BUTTON_DOWN:
            case SDL_EVENT_PEN_BUTTON_UP:
            {
                FSDLWindow* Window = FindSDLWindow(Event.pbutton.windowID);
                if (!Window) break;

                FSDLPenState& State = FindOrAddPenState(Event.pbutton.which);
                State.SDLWindowId = Event.pbutton.windowID;
                State.X = Event.pbutton.x;
                State.Y = Event.pbutton.y;
                State.bInContact = (Event.pbutton.pen_state & SDL_PEN_INPUT_DOWN) != 0;
                State.bEraser = (Event.pbutton.pen_state & SDL_PEN_INPUT_ERASER_TIP) != 0;
                AddPenPointerEvent(
                    State, *Window,
                    Event.pbutton.down
                        ? EApplicationEventType::PointerButtonDown
                        : EApplicationEventType::PointerButtonUp,
                    Event.pbutton.button > 0
                        ? static_cast<uint32_t>(Event.pbutton.button - 1) : 0,
                    OutEvents);
                break;
            }

            case SDL_EVENT_PEN_AXIS:
            {
                FSDLWindow* Window = FindSDLWindow(Event.paxis.windowID);
                if (!Window) break;

                FSDLPenState& State = FindOrAddPenState(Event.paxis.which);
                State.SDLWindowId = Event.paxis.windowID;
                State.X = Event.paxis.x;
                State.Y = Event.paxis.y;
                State.bInContact = (Event.paxis.pen_state & SDL_PEN_INPUT_DOWN) != 0;
                State.bEraser = (Event.paxis.pen_state & SDL_PEN_INPUT_ERASER_TIP) != 0;
                switch (Event.paxis.axis)
                {
                case SDL_PEN_AXIS_PRESSURE:
                    State.Pressure = Event.paxis.value;
                    break;
                case SDL_PEN_AXIS_XTILT:
                    State.TiltX = Event.paxis.value;
                    break;
                case SDL_PEN_AXIS_YTILT:
                    State.TiltY = Event.paxis.value;
                    break;
                case SDL_PEN_AXIS_ROTATION:
                    State.Rotation = Event.paxis.value;
                    break;
                default:
                    break;
                }
                AddPenPointerEvent(
                    State, *Window, EApplicationEventType::PointerMove,
                    0, OutEvents);
                break;
            }

            case SDL_EVENT_PEN_PROXIMITY_OUT:
            {
                for (int32 Index = 0; Index < PenStates.Num(); ++Index)
                {
                    if (PenStates[Index].Id != Event.pproximity.which)
                        continue;

                    const FSDLPenState State = PenStates[Index];
                    FSDLWindow* Window = FindSDLWindow(State.SDLWindowId);
                    if (!Window)
                        Window = FindSDLWindow(Event.pproximity.windowID);
                    const SDL_WindowID SDLId = Window
                        ? Window->GetSDLWindowId() : State.SDLWindowId;
                    if (Window)
                    {
                        FSDLPenState LeaveState = State;
                        LeaveState.SDLWindowId = SDLId;
                        AddPenPointerEvent(
                            LeaveState, *Window,
                            State.bInContact
                                ? EApplicationEventType::PointerCancel
                                : EApplicationEventType::PointerLeave,
                            0, OutEvents);
                    }
                    // Remove the ID even when the owning native window has already
                    // gone away. A proximity-out event can omit windowID entirely.
                    PenStates.RemoveAt(Index);
                    break;
                }
                break;
            }

            case SDL_EVENT_MOUSE_MOTION:
            {
                if (Event.motion.which == SDL_TOUCH_MOUSEID
                    || Event.motion.which == SDL_PEN_MOUSEID)
                    break;

                FSDLWindow* Window = FindSDLWindow(Event.motion.windowID);
                if (!Window) break;

                OutEvents.Add(FApplicationEvent::MakeMouseMove(
                    Window->GetId(),
                    Event.motion.x,
                    Event.motion.y,
                    Event.motion.xrel,
                    Event.motion.yrel,
                    Window->GetPixelDensity()));
                break;
            }

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
            {
                if (Event.button.which == SDL_TOUCH_MOUSEID
                    || Event.button.which == SDL_PEN_MOUSEID)
                    break;

                FSDLWindow* Window = FindSDLWindow(Event.button.windowID);
                if (!Window) break;

                const EMouseButton Button = TranslateMouseButton(Event.button.button);
                if (Button == EMouseButton::Count) break;

                OutEvents.Add(FApplicationEvent::MakeMouseButton(
                    Window->GetId(),
                    Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN,
                    Button,
                    Event.button.x,
                    Event.button.y,
                    Event.button.clicks,
                    Window->GetPixelDensity()));
                break;
            }

            case SDL_EVENT_MOUSE_WHEEL:
            {
                if (Event.wheel.which == SDL_TOUCH_MOUSEID
                    || Event.wheel.which == SDL_PEN_MOUSEID)
                    break;

                float X = Event.wheel.x;
                float Y = Event.wheel.y;

                if (Event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED)
                {
                    X = -X;
                    Y = -Y;
                }

                FSDLWindow* Window = FindSDLWindow(Event.wheel.windowID);
                if (!Window) break;

                OutEvents.Add(FApplicationEvent::MakeMouseWheel(
                    Window->GetId(),
                    X,
                    Y,
                    Event.wheel.mouse_x,
                    Event.wheel.mouse_y,
                    Window->GetPixelDensity()));
                break;
            }

            default:
                break;
            }
        }
        
        FWindowId AllocateWindowId()
        {
            if (NextWindowId == InvalidWindowId)
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[SDL] Window ID space exhausted.");

                return InvalidWindowId;
            }

            return NextWindowId++;
        }

    private:
        TArray<FSDLWindow*> Windows;

        SDL_Cursor* CurrentCursor = nullptr;
        TArray<FSDLPenState> PenStates;
        SDL_InitFlags InitializedSubsystems = 0;

        FWindowId NextWindowId = 1;

        bool bInitialized = false;
        bool bHeadlessMode = false;
    };
}

FPlatformApplication* CreateSDLApplication()
{
    return new FSDLApplication();
}