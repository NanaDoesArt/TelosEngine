#pragma once

#include "EngineAPI.h"
#include "Engine/RenderTarget.h"
#include "Math/IntRect.h"
#include "Math/Math.h"

class FRenderTargetResource;

// ==============================================================================
// A viewport.
//
// A viewport is a render target backed by a window's drawable surface. It owns the
// renderer resource lifecycle through FRenderResource: InitRHI() binds the target's
// color texture, ReleaseRHI() drops the binding. Surface owns the window and swap
// chain; the scene viewport manager owns input policy.
//
// The viewport also carries the pixel rectangle it actually draws into, so a scene
// viewport can occupy part of a larger window target without owning the window.
// ==============================================================================
class Engine_API FViewport : public FRenderTarget, protected FRenderResource
{
public:
    FViewport() = default;
    explicit FViewport(FRenderTargetResource* InResource);
    ~FViewport() override;

    FViewport(const FViewport&) = delete;
    FViewport& operator=(const FViewport&) = delete;

    //~ Begin FRenderTarget Interface.
    FIntPoint GetSizeXY() const override
    {
        return FIntPoint(static_cast<int32_t>(SizeX), static_cast<int32_t>(SizeY));
    }

    FRenderTargetResource* GetRenderTargetResource() const override { return Resource; }
    //~ End FRenderTarget Interface.

    FIntPoint GetInitialPositionXY() const
    {
        return FIntPoint(InitialPositionX, InitialPositionY);
    }

    //~ Begin FRenderResource Interface.
    void InitRHI() override;
    void ReleaseRHI() override;
    //~ End FRenderResource Interface.

    // Rebinds the viewport to a renderer target resource and reinitializes its RHI
    // state. Passing null releases the current binding.
    void SetRenderTargetResource(FRenderTargetResource* InResource);

    void SetInitialSizeAndPosition(
        uint32_t InSizeX,
        uint32_t InSizeY,
        int32_t InPositionX = 0,
        int32_t InPositionY = 0);

    void Resize(uint32_t InSizeX, uint32_t InSizeY);

    bool IsValid() const;

    // Pixel rectangle this viewport draws into, relative to the render target.
    void SetRect(const FIntRect& InRect);
    const FIntRect& GetRect() const { return Rect; }

    bool Contains(const FIntPoint& TargetPoint) const;

    // Maps a window-space point into target pixels first, then into viewport-local
    // coordinates. The window size is the framebuffer size, not the OS window size.
    bool MapWindowPoint(
        float WindowX,
        float WindowY,
        uint32_t WindowWidth,
        uint32_t WindowHeight,
        FVector2D& OutViewportPoint) const;

    // Maps target-pixel coordinates into viewport-local coordinates.
    bool MapTargetPoint(float TargetX, float TargetY, FVector2D& OutViewportPoint) const;

protected:
    FRenderTargetResource* Resource = nullptr;
    FIntRect Rect;
    uint32_t SizeX = 0;
    uint32_t SizeY = 0;
    int32_t InitialPositionX = 0;
    int32_t InitialPositionY = 0;
};
