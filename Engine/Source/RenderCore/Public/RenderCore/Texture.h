#pragma once

#include <cstdint>

#include "RenderCoreAPI.h"
#include "RenderDevice.h"
#include "HAL/PixelFormat.h"
#include "RenderCore/RenderResource.h"
#include "Templates/SmartPointer.h"

class IRHITexture;
class IRHITextureView;
class IRHISampler;
class IRHIDevice;
struct FRHISamplerDesc;

// ================================================================================
// Renderer-facing texture description and resource.
//
// This is not an RHI texture: it is the renderer-facing description and lifetime
// wrapper. Create(IRHIDevice&, ...) owns an allocated RHI texture, CreateExternal()
// wraps a target-owned attachment, and Create(desc) remains a logical placeholder.
// Higher layers never reach through to backend handles.
// ==============================================================================
struct FTextureDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t Depth = 1;
    uint32_t NumMips = 1;

    EPixelFormat Format = EPixelFormat::RGBA8;
    bool bRenderTarget = false;
    bool bStorage = false;
    // Depth formats default to attachment-only so backends can deny shader
    // resource creation on depth images. Set this to also sample the depth
    // texture; creation fails if the backend does not report sampled support.
    bool bSampleable = false;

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
    bool Create(FRenderDevice& Device, const FTextureDesc& InDesc);
    // Wraps a target-owned RHI attachment without taking ownership of it.
    bool CreateExternal(FRenderDevice& Device, const FTextureDesc& InDesc, IRHITexture* InTexture);
    void Destroy();
    bool Update(uint8_t Mip, uint16_t X, uint16_t Y, uint16_t Width, uint16_t Height, const void* Data, uint32_t DataSize);

    bool IsValid() const;
    uint64_t GetGeneration() const { return Generation; }
    const FTextureDesc& GetDesc() const { return Desc; }
    IRHITexture* GetRHITexture() const { return ExternalTexture ? ExternalTexture : OwnedTexture.Get(); }
    IRHITextureView* GetRHITextureView() const { return TextureView.Get(); }
    IRHISampler* GetRHISampler() const { return Sampler.Get(); }

protected:
    void InitRHI() override {}
    void ReleaseRHI() override {}

private:
    friend class FSurfaceTextureViewport;
    bool SetSampler(FRenderDevice& Device, const FRHISamplerDesc& InDesc);

    FTextureDesc Desc;
    IRHITexture* ExternalTexture = nullptr;
    TUniquePtr<IRHITexture> OwnedTexture;
    TUniquePtr<IRHITextureView> TextureView;
    TUniquePtr<IRHISampler> Sampler;
    uint64_t Generation = 1;
    bool bValid = false;
};

// A 2D texture is the common case. It exists as a distinct type so APIs can ask for
// "a 2D texture" without inspecting the description's depth.
class RenderCore_API FTexture2D final : public FTexture
{
public:
    using FTexture::Create;
    bool Create(uint32_t Width, uint32_t Height, EPixelFormat Format, bool bRenderTarget = false);
};
