#include "RenderCore/Texture.h"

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
    Initialize();
    return true;
}

void FTexture::Destroy()
{
    Release();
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
