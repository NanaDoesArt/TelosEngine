#include "RenderCore/Texture.h"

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
        RHIDesc.UsageFlags =
            ERHITextureUsageFlags::DepthStencil | ERHITextureUsageFlags::ShaderResource;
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
        return false;

    FRHITextureViewDesc ViewDesc;
    ViewDesc.Texture = NewTexture.Get();
    ViewDesc.Format = RHIDesc.Format;
    ViewDesc.MipLevelCount = RHIDesc.NumMips;
    ViewDesc.ArrayLayerCount = RHIDesc.ArrayLayers;
    ViewDesc.DebugName = "RenderCoreTextureView";
    TUniquePtr<IRHITextureView> NewView = NativeDevice->CreateTextureView(ViewDesc);
    TUniquePtr<IRHISampler> NewSampler = NativeDevice->CreateSampler(FRHISamplerDesc{});
    if (!NewView.IsValid() || !NewView->IsValid() || !NewSampler.IsValid() || !NewSampler->IsValid())
        return false;

    Destroy();
    Desc = InDesc;
    OwnedTexture = TUniquePtr<IRHITexture>(NewTexture.Release());
    TextureView = TUniquePtr<IRHITextureView>(NewView.Release());
    Sampler = TUniquePtr<IRHISampler>(NewSampler.Release());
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
    TUniquePtr<IRHISampler> NewSampler = NativeDevice->CreateSampler(FRHISamplerDesc{});
    if (!NewView.IsValid() || !NewView->IsValid() || !NewSampler.IsValid() || !NewSampler->IsValid())
        return false;
    Destroy();
    Desc = InDesc;
    OwnedTexture.Reset();
    ExternalTexture = InTexture;
    TextureView = TUniquePtr<IRHITextureView>(NewView.Release());
    Sampler = TUniquePtr<IRHISampler>(NewSampler.Release());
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

    // A logical FTexture may exist before it is backed by a GPU allocation.
    // Once it owns or wraps a native texture, the explicit view and sampler are
    // required for resource binding.
    if (!ExternalTexture && !OwnedTexture.IsValid())
        return true;

    return TextureView.IsValid() && TextureView->IsValid()
        && Sampler.IsValid() && Sampler->IsValid();
}

void FTexture::Destroy()
{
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
