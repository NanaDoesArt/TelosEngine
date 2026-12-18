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
    Initialize();
    return true;
}

bool FTexture::Create(IRHIDevice& Device, const FTextureDesc& InDesc)
{
    if (!InDesc.IsValid())
        return false;

    FRHITextureDesc RHIDesc;
    RHIDesc.Width = InDesc.Width;
    RHIDesc.Height = InDesc.Height;
    RHIDesc.Depth = InDesc.Depth;
    RHIDesc.NumMips = InDesc.NumMips;
    RHIDesc.Format = ToRHITextureFormat(InDesc.Format);
    const bool bDepthFormat = InDesc.Format == EPixelFormat::D24S8
        || InDesc.Format == EPixelFormat::D32Float;
    RHIDesc.Usage = bDepthFormat
        ? ERHITextureUsage::DepthStencil
        : (InDesc.bRenderTarget
            ? ERHITextureUsage::RenderTarget
            : (InDesc.bStorage ? ERHITextureUsage::Storage : ERHITextureUsage::ShaderResource));
    RHIDesc.DebugName = "RenderCoreTexture";

    TUniquePtr<IRHITexture> NewTexture = Device.CreateTexture(RHIDesc);
    if (!NewTexture.IsValid() || !NewTexture->IsValid())
        return false;

    Destroy();
    Desc = InDesc;
    OwnedTexture = TUniquePtr<IRHITexture>(NewTexture.Release());
    Initialize();
    return true;
}

bool FTexture::CreateExternal(const FTextureDesc& InDesc, IRHITexture* InTexture)
{
    if (!InDesc.IsValid() || !InTexture || !InTexture->IsValid())
    {
        return false;
    }

    Destroy();
    Desc = InDesc;
    OwnedTexture.Reset();
    ExternalTexture = InTexture;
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
    return Texture && Texture->Update(Mip, X, Y, Width, Height, Data, DataSize);
}

bool FTexture::IsValid() const
{
    return Desc.IsValid()
        && (!ExternalTexture || ExternalTexture->IsValid())
        && (!OwnedTexture.IsValid() || OwnedTexture->IsValid());
}

void FTexture::Destroy()
{
    Release();
    ExternalTexture = nullptr;
    OwnedTexture.Reset();
    Desc = FTextureDesc();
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
