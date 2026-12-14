#include "Render/SurfaceRenderTarget.h"

#include "RHI/RHIDevice.h"

FSurfaceRenderTarget::~FSurfaceRenderTarget()
{
    Destroy();
}

bool FSurfaceRenderTarget::Create(IRHIDevice& InDevice, const FSurfaceRenderTargetDesc& Desc)
{
    FRenderTargetResourceDesc ResourceDesc;
    ResourceDesc.Width = Desc.Width;
    ResourceDesc.Height = Desc.Height;
    ResourceDesc.ColorFormat = Desc.ColorFormat;
    ResourceDesc.DepthFormat = Desc.DepthFormat;
    ResourceDesc.bWindow = Desc.bWindow;
    ResourceDesc.bVSync = Desc.bVSync;
    ResourceDesc.Window = Desc.Window;

    return Resource.Create(InDevice, ResourceDesc);
}

void FSurfaceRenderTarget::Destroy()
{
    Resource.Destroy();
}
