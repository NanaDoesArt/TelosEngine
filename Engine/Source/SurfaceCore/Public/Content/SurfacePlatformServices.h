#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/String.h"

#include <cstdint>

// Cursor intent expressed by Surface content. The platform layer chooses the
// closest native cursor supported by the current windowing backend.
enum class ESurfaceCursor : uint8_t
{
    Default,
    Text,
    Pointer,
    Crosshair,
    Move,
    ResizeAll,
    ResizeHorizontal,
    ResizeVertical,
    ResizeDiagonalNESW,
    ResizeDiagonalNWSE,
    Wait,
    NotAllowed
};

// Services requested by the content backend but implemented by the host
// application. SurfaceCore remains independent from Application and any
// concrete windowing system.
class SurfaceCore_API ISurfacePlatformServices
{
public:
    virtual ~ISurfacePlatformServices() = default;

    virtual FString GetClipboardText() = 0;
    virtual void SetClipboardText(const FString& Text) = 0;
    virtual void SetCursor(ESurfaceCursor Cursor) = 0;

    // Coordinates are in the active Surface context's logical coordinate space.
    virtual void ActivateTextInput(float CaretX, float CaretY, float LineHeight) = 0;
    virtual void DeactivateTextInput() = 0;
};
