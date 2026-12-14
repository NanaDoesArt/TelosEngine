#pragma once

#include "EngineAPI.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "RenderCore/RenderGraphResources.h"
#include "RenderCore/RenderResource.h"
#include "RenderCore/Texture.h"

class FRenderTargetResource;

// ==============================================================================
// Display description of a render target.
//
// These mirror the properties a game/renderer needs when presenting a target. The
// current slice is SDR-only; the HDR values are descriptive placeholders until the
// backend exposes an HDR swap chain.
// ==============================================================================
enum class EDisplayColorGamut
{
    sRGB_D65,
};

enum class EDisplayOutputFormat
{
    SDR_sRGB,
    HDR_LinearEXR,
    HDR_LinearNoToneCurve,
    HDR_LinearWithToneCurve,
};

// ==============================================================================
// High-level render target interface.
//
// This is the game-thread-facing render target contract: size, display properties,
// and renderer-level texture accessors. It deliberately returns renderer resources
// (FTexture/FRDGTexture), not RHI handles, so Engine code never depends on a backend.
//
// FViewport implements this interface for window-backed targets; concrete offscreen
// targets derive from it in the same way.
// ==============================================================================
class Engine_API FRenderTarget
{
public:
    FRenderTarget();
    virtual ~FRenderTarget();

    FRenderTarget(const FRenderTarget&) = delete;
    FRenderTarget& operator=(const FRenderTarget&) = delete;

    // Accessor for the renderer texture this target is currently bound to.
    virtual const FTexture* GetRenderTargetTexture() const;

    // Texture used when reading from the target. Most targets return the same
    // texture as GetRenderTargetTexture(); cubemaps and similar may differ.
    virtual const FTexture* GetShaderResourceTexture() const;

    // Returns an RDG-visible texture for this target. External-target registration
    // arrives with the render-graph executor; until then this returns null.
    virtual FRDGTextureRef GetRenderTargetTexture(FRDGBuilder& GraphBuilder) const;

    virtual FIntPoint GetSizeXY() const = 0;

    // Display gamma expected when rendering to this target.
    virtual float GetDisplayGamma() const;
    static float GetEngineDisplayGamma();

    virtual EDisplayColorGamut GetDisplayColorGamut() const { return EDisplayColorGamut::sRGB_D65; }
    virtual EDisplayOutputFormat GetDisplayOutputFormat() const { return EDisplayOutputFormat::SDR_sRGB; }
    virtual bool GetSceneHDREnabled() const { return false; }
    virtual float GetMinimumLuminanceInNits() const { return 0.0f; }
    virtual float GetMaximumLuminanceInNits() const { return 100.0f; }
    virtual float GetMaximumFullFrameLuminanceInNits() const { return 100.0f; }
    virtual float GetHDRPaperWhiteInNits() const { return 203.0f; }

    // Freeze/unfreeze hooks used by debug tooling; the slice has no command queue.
    virtual void ProcessToggleFreezeCommand() {}
    virtual bool HasToggleFreezeCommand() { return false; }

    uint32_t GetWidth() const { return static_cast<uint32_t>(GetSizeXY().X); }
    uint32_t GetHeight() const { return static_cast<uint32_t>(GetSizeXY().Y); }
    float GetAspectRatio() const;

    // Renderer bridge. Engine render-target subclasses return the renderer resource
    // they draw through; gameplay code must treat it as opaque and must not retain it.
    virtual FRenderTargetResource* GetRenderTargetResource() const { return nullptr; }

protected:
    // Renderer texture bound by InitRHI(). Subclasses set this from their resource.
    const FTexture* RenderTargetTexture = nullptr;
};

// ==============================================================================
// Offscreen render target.
//
// This is the non-window counterpart to FViewport: it wraps an existing renderer
// target resource and exposes it through the FRenderTarget contract.
// ==============================================================================
class Engine_API FViewportRenderTarget final : public FRenderTarget, protected FRenderResource
{
public:
    FViewportRenderTarget(FRenderTargetResource& InResource, const FLinearColor& InClearColor);
    ~FViewportRenderTarget() override;

    FViewportRenderTarget(const FViewportRenderTarget&) = delete;
    FViewportRenderTarget& operator=(const FViewportRenderTarget&) = delete;

    //~ Begin FRenderTarget Interface.
    FIntPoint GetSizeXY() const override;
    FRenderTargetResource* GetRenderTargetResource() const override { return Resource; }
    //~ End FRenderTarget Interface.

    //~ Begin FRenderResource Interface.
    void InitRHI() override;
    void ReleaseRHI() override;
    //~ End FRenderResource Interface.

    bool IsValid() const;

    const FLinearColor& GetClearColor() const { return ClearColor; }
    void SetClearColor(const FLinearColor& InColor) { ClearColor = InColor; }

private:
    FRenderTargetResource* Resource = nullptr;
    FLinearColor ClearColor{ 0.10f, 0.12f, 0.16f, 1.0f };
};
