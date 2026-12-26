#include "RenderCore/Texture.h"

#include "Core.h"
#include "RHI/RHIDevice.h"

namespace
{
    ERHIFormat ToRHITextureFormat(EPixelFormat Format)
    {
        switch (Format)
        {
        case EPixelFormat::BGRA8: return ERHIFormat::BGRA8Unorm;
        case EPixelFormat::RGBA8: return ERHIFormat::RGBA8Unorm;
        case EPixelFormat::RGBA8Srgb: return ERHIFormat::RGBA8Srgb;
        case EPixelFormat::RGBA16Float: return ERHIFormat::RGBA16Float;
        case EPixelFormat::RGBA32Float: return ERHIFormat::RGBA32Float;
        case EPixelFormat::D24S8: return ERHIFormat::D24S8;
        case EPixelFormat::D32Float: return ERHIFormat::D32Float;
        case EPixelFormat::Unknown: default: return ERHIFormat::Unknown;
        }
    }
}

FTexture::FTexture() noexcept = default;

FTexture::~FTexture()
{
    Destroy();
}

bool FTexture::Create(const FTextureDesc& InDesc)
{
    if (!InDesc.IsValid())
    {
        return false;
    }

    Destroy();
    Desc = InDesc;
    ExternalTexture = nullptr;
    OwnedTexture.Reset();
    TextureView.Reset();
    Sampler.Reset();
    Initialize();
    bValid = true;
    return true;
}

bool FTexture::Create(FRenderDevice& Device, const FTextureDesc& InDesc)
{
    if (!InDesc.IsValid())
        return false;

    IRHIDevice* NativeDevice = Device.GetRHI();
    if (!NativeDevice) return false;

    FRHITextureDesc RHIDesc;
    RHIDesc.Width = InDesc.Width;
    RHIDesc.Height = InDesc.Height;
    RHIDesc.Depth = InDesc.Depth;
    RHIDesc.NumMips = InDesc.NumMips;
    RHIDesc.Format = ToRHITextureFormat(InDesc.Format);
    const bool bDepthFormat = InDesc.Format == EPixelFormat::D24S8
        || InDesc.Format == EPixelFormat::D32Float;
    if (bDepthFormat)
    {
        RHIDesc.UsageFlags = ERHITextureUsageFlags::DepthStencil;
        if (InDesc.bSampleable)
            RHIDesc.UsageFlags = RHIDesc.UsageFlags | ERHITextureUsageFlags::ShaderResource;
    }
    else
    {
        // RenderCore exposes Update() and GPU readback for owned color textures,
        // so these allocations must support the backend's upload/copy paths.
        RHIDesc.UsageFlags =
            ERHITextureUsageFlags::ShaderResource
            | ERHITextureUsageFlags::TransferDestination
            | ERHITextureUsageFlags::TransferSource;
        if (InDesc.bRenderTarget)
        {
            RHIDesc.UsageFlags = RHIDesc.UsageFlags
                | ERHITextureUsageFlags::RenderTarget;
        }
        if (InDesc.bStorage)
            RHIDesc.UsageFlags = RHIDesc.UsageFlags | ERHITextureUsageFlags::Storage;
    }
    RHIDesc.DebugName = "RenderCoreTexture";

    TUniquePtr<IRHITexture> NewTexture = NativeDevice->CreateTexture(RHIDesc);
    if (!NewTexture.IsValid() || !NewTexture->IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore] Failed to create texture (format={}, extent={}x{}, usage={}, sampleable={}).",
            static_cast<uint32_t>(InDesc.Format), InDesc.Width, InDesc.Height,
            static_cast<uint32_t>(RHIDesc.UsageFlags), InDesc.bSampleable);
        return false;
    }

    FRHITextureViewDesc ViewDesc;
    ViewDesc.Texture = NewTexture.Get();
    ViewDesc.Format = RHIDesc.Format;
    ViewDesc.MipLevelCount = RHIDesc.NumMips;
    ViewDesc.ArrayLayerCount = RHIDesc.ArrayLayers;
    ViewDesc.DebugName = "RenderCoreTextureView";
    TUniquePtr<IRHITextureView> NewView = NativeDevice->CreateTextureView(ViewDesc);
    const bool bNeedsSampler = !bDepthFormat || InDesc.bSampleable;
    TUniquePtr<IRHISampler> NewSampler;
    if (bNeedsSampler)
        NewSampler = NativeDevice->CreateSampler(FRHISamplerDesc{});
    if (!NewView.IsValid() || !NewView->IsValid()
        || (bNeedsSampler && (!NewSampler.IsValid() || !NewSampler->IsValid())))
        return false;

    Destroy();
    Desc = InDesc;
    OwnedTexture = TUniquePtr<IRHITexture>(NewTexture.Release());
    TextureView = TUniquePtr<IRHITextureView>(NewView.Release());
    Sampler = TUniquePtr<IRHISampler>(NewSampler.Release());
    bValid = true;
    Initialize();
    return true;
}

bool FTexture::SetSampler(FRenderDevice& Device, const FRHISamplerDesc& InDesc)
{
    if (!Device.IsInitialized() || (!OwnedTexture.IsValid() && !ExternalTexture))
        return false;

    IRHIDevice* NativeDevice = Device.GetRHI();
    if (!NativeDevice)
        return false;

    TUniquePtr<IRHISampler> NewSampler = NativeDevice->CreateSampler(InDesc);
    if (!NewSampler.IsValid() || !NewSampler->IsValid())
        return false;

    Sampler = TUniquePtr<IRHISampler>(NewSampler.Release());
    ++Generation;
    if (Generation == 0)
        ++Generation;
    bValid = true;
    return true;
}

bool FTexture::CreateExternal(FRenderDevice& Device, const FTextureDesc& InDesc, IRHITexture* InTexture)
{
    if (!Device.IsInitialized() || !InDesc.IsValid() || !InTexture || !InTexture->IsValid())
    {
        return false;
    }

    IRHIDevice* NativeDevice = Device.GetRHI();
    if (!NativeDevice) return false;

    FRHITextureViewDesc ViewDesc;
    ViewDesc.Texture = InTexture;
    ViewDesc.Format = InTexture->GetDesc().Format;
    ViewDesc.MipLevelCount = InTexture->GetDesc().NumMips;
    ViewDesc.ArrayLayerCount = InTexture->GetDesc().ArrayLayers;
    ViewDesc.DebugName = "RenderCoreExternalTextureView";
    TUniquePtr<IRHITextureView> NewView = NativeDevice->CreateTextureView(ViewDesc);
    const bool bDepthFormat = InDesc.Format == EPixelFormat::D24S8
        || InDesc.Format == EPixelFormat::D32Float;
    const bool bNeedsSampler = !bDepthFormat || InDesc.bSampleable;
    TUniquePtr<IRHISampler> NewSampler;
    if (bNeedsSampler)
        NewSampler = NativeDevice->CreateSampler(FRHISamplerDesc{});
    if (!NewView.IsValid() || !NewView->IsValid()
        || (bNeedsSampler && (!NewSampler.IsValid() || !NewSampler->IsValid())))
        return false;
    Destroy();
    Desc = InDesc;
    OwnedTexture.Reset();
    ExternalTexture = InTexture;
    TextureView = TUniquePtr<IRHITextureView>(NewView.Release());
    Sampler = TUniquePtr<IRHISampler>(NewSampler.Release());
    bValid = true;
    return true;
}

bool FTexture::Update(
    uint8_t Mip,
    uint16_t X,
    uint16_t Y,
    uint16_t Width,
    uint16_t Height,
    const void* Data,
    uint32_t DataSize)
{
    IRHITexture* Texture = GetRHITexture();
    if (!Texture || !Data || !DataSize) return false;
    FRHITextureRegion Region;
    Region.MipLevel = Mip; Region.X = X; Region.Y = Y;
    Region.Width = Width; Region.Height = Height; Region.Depth = 1;
    return Texture->Update(Region, Data, DataSize);
}

bool FTexture::IsValid() const
{
    if (!Desc.IsValid()
        || (ExternalTexture && !ExternalTexture->IsValid())
        || (OwnedTexture.IsValid() && !OwnedTexture->IsValid()))
    {
        return false;
    }
    return bValid;
}

void FTexture::Destroy()
{
    bValid = false;
    Release();
    ExternalTexture = nullptr;
    TextureView.Reset();
    Sampler.Reset();
    OwnedTexture.Reset();
    Desc = FTextureDesc();
    ++Generation;
    if (Generation == 0)
        ++Generation;
}

bool FTexture2D::Create(
    uint32_t Width,
    uint32_t Height,
    EPixelFormat Format,
    bool bRenderTarget)
{
    FTextureDesc Desc;
    Desc.Width = Width;
    Desc.Height = Height;
    Desc.Depth = 1;
    Desc.NumMips = 1;
    Desc.Format = Format;
    Desc.bRenderTarget = bRenderTarget;
    return FTexture::Create(Desc);
}
