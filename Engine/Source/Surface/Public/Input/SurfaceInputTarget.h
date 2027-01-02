#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"

#include <cstdint>

// Input policy is independent of visual composition. Targets are queried from
// highest priority to lowest priority; a pass-through target never owns input.
enum class ESurfaceInputPolicy : uint8_t
{
    PassThrough, // Skip this target and continue hit testing.
    Observe,     // Dispatch first; continue unless consumed or policy changes to exclusive.
    Handle,      // This target exclusively owns events within its bounds.
    Block,       // Consume without dispatching to this or lower targets.
    Modal        // This target owns input even outside bounds and supersedes active pointer capture.
};

class Surface_API ISurfaceInputTarget
{
public:
    virtual ~ISurfaceInputTarget() = default;

    virtual bool IsInputTargetValid() const = 0;
    virtual FIntRect GetInputRect() const = 0;
    virtual int32_t GetInputPriority() const = 0;
    virtual bool HasInputKeyboardFocus() const { return false; }
    virtual ESurfaceInputPolicy GetInputPolicy(
        const FApplicationEvent& Event,
        const FIntPoint& LocalPoint) const = 0;
    virtual bool OnSurfaceInput(
        const FApplicationEvent& Event,
        const FIntPoint& LocalPoint) = 0;
    virtual void OnSurfaceFocusChanged(bool bFocused) { (void)bFocused; }
    virtual void OnSurfaceHoverChanged(bool bHovered) { (void)bHovered; }
    virtual void OnSurfacePointerHoverChanged(
        const FApplicationEvent& Event, bool bHovered)
    {
        (void)Event;
        (void)bHovered;
    }
};
