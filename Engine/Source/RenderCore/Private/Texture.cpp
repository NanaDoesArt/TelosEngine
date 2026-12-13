#include "RenderCore/Texture.h"

#include "RHI/RHIDevice.h"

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
    ExternalTexture = InTexture;
    return true;
}

bool FTexture::IsValid() const
{
    return Desc.IsValid() && (!ExternalTexture || ExternalTexture->IsValid());
}

void FTexture::Destroy()
{
    Release();
    ExternalTexture = nullptr;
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
