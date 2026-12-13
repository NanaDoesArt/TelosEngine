#pragma once

#include "RenderCoreAPI.h"
#include "HAL/PixelFormat.h"
#include "RenderCore/RenderResource.h"

class IRHITexture;

#include <cstdint>

// ==============================================================================
// Renderer-facing texture description and resource.
//
// This is not an RHI texture: it is the renderer's description of a texture that
// a backend will eventually realize. The current RHI slice has no texture creation
// yet, so the resource tracks its description and validity and leaves the backend
// hooks empty. Higher layers must not reach through to a backend texture handle.
// ==============================================================================
struct FTextureDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t Depth = 1;
    uint32_t NumMips = 1;

    EPixelFormat Format = EPixelFormat::RGBA8;
    bool bRenderTarget = false;

    bool IsValid() const
    {
        return Width > 0 && Height > 0 && Depth > 0 && NumMips > 0
            && Format != EPixelFormat::Unknown;
    }
};

class RenderCore_API FTexture : public FRenderResource
{
public:
    FTexture() = default;
    ~FTexture() override;

    bool Create(const FTextureDesc& InDesc);
    // Wraps a target-owned RHI attachment without taking ownership of it.
    bool CreateExternal(const FTextureDesc& InDesc, IRHITexture* InTexture);
    void Destroy();

    bool IsValid() const;
    const FTextureDesc& GetDesc() const { return Desc; }

protected:
    void InitRHI() override {}
    void ReleaseRHI() override {}

private:
    FTextureDesc Desc;
    IRHITexture* ExternalTexture = nullptr;
};

// A 2D texture is the common case. It exists as a distinct type so APIs can ask for
// "a 2D texture" without inspecting the description's depth.
class RenderCore_API FTexture2D final : public FTexture
{
public:
    bool Create(uint32_t Width, uint32_t Height, EPixelFormat Format, bool bRenderTarget = false);
};
