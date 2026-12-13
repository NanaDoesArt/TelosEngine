#include "RenderCore/RenderTargetResource.h"

#include "Core.h"
#include "RHI/RHIDevice.h"

namespace
{
    ERHIFormat ToRHIFormat(EPixelFormat Format)
    {
        switch (Format)
        {
        case EPixelFormat::BGRA8:
            return ERHIFormat::BGRA8Unorm;
        case EPixelFormat::RGBA8:
            return ERHIFormat::RGBA8Unorm;
        case EPixelFormat::RGBA8Srgb:
            return ERHIFormat::RGBA8Srgb;
        case EPixelFormat::D24S8:
            return ERHIFormat::D24S8;
        case EPixelFormat::D32Float:
            return ERHIFormat::D32Float;
        case EPixelFormat::Unknown:
        default:
            return ERHIFormat::Unknown;
        }
    }
}

FRenderPass::FRenderPass(TUniquePtr<IRHIPass> InPass)
    : Pass(TUniquePtr<IRHIPass>(InPass.Release()))
{
}

FRenderPass::~FRenderPass() = default;

void FRenderPass::Begin(FRenderTargetResource& Target, const FIntRect& Viewport)
{
    if (!Pass.IsValid() || !Target.GetRHITarget())
    {
        return;
    }

    const FRHIRect RHIRect(
        Viewport.Min.X,
        Viewport.Min.Y,
        static_cast<uint32_t>(Viewport.Width()),
        static_cast<uint32_t>(Viewport.Height()));

    Pass->Begin(*Target.GetRHITarget(), RHIRect);
}

void FRenderPass::SetClearColor(const FLinearColor& Color)
{
    if (Pass.IsValid())
    {
        Pass->SetClearColor(FRHIColor(Color.R, Color.G, Color.B, Color.A));
    }
}

void FRenderPass::Clear()
{
    if (Pass.IsValid())
    {
        Pass->Clear();
    }
}

void FRenderPass::End()
{
    if (Pass.IsValid())
    {
        Pass->End();
    }
}

FRenderTargetResource::~FRenderTargetResource()
{
    Destroy();
}

bool FRenderTargetResource::Create(IRHIDevice& InDevice, const FRenderTargetResourceDesc& Desc)
{
    Destroy();

    if (Desc.Width == 0 || Desc.Height == 0)
    {
        return false;
    }

    FRHIRenderTargetDesc RHIDesc;
    RHIDesc.Kind = Desc.bWindow ? ERHIRenderTargetKind::Window : ERHIRenderTargetKind::Offscreen;
    RHIDesc.Width = Desc.Width;
    RHIDesc.Height = Desc.Height;
    RHIDesc.ColorFormat = ToRHIFormat(Desc.ColorFormat);
    RHIDesc.DepthFormat = ToRHIFormat(Desc.DepthFormat);
    RHIDesc.Window = Desc.Window;
    RHIDesc.bVSync = Desc.bVSync;

    Device = &InDevice;
    Target = Device->CreateRenderTarget(RHIDesc);
    if (!Target.IsValid())
    {
        Device = nullptr;
        return false;
    }

    PrimaryPass = CreatePass(Desc.bWindow ? "SurfaceWindowPass" : "RenderTargetPass");
    if (!PrimaryPass.IsValid())
    {
        Target.Reset();
        Device = nullptr;
        return false;
    }

    FTextureDesc ColorDesc;
    ColorDesc.Width = Desc.Width;
    ColorDesc.Height = Desc.Height;
    ColorDesc.Depth = 1;
    ColorDesc.NumMips = 1;
    ColorDesc.Format = Desc.ColorFormat;
    ColorDesc.bRenderTarget = true;
    IRHITexture* ColorAttachment = Target->GetColorTexture();
    if (ColorAttachment)
    {
        if (!ColorTexture.CreateExternal(ColorDesc, ColorAttachment))
        {
            PrimaryPass.Reset();
            Target.Reset();
            Device = nullptr;
            return false;
        }
    }
    else if (!Desc.bWindow)
    {
        PrimaryPass.Reset();
        Target.Reset();
        Device = nullptr;
        return false;
    }

    Width = Desc.Width;
    Height = Desc.Height;
    bWindowTarget = Desc.bWindow;
    return true;
}

void FRenderTargetResource::Destroy()
{
    ColorTexture.Destroy();
    PrimaryPass.Reset();
    Target.Reset();
    Device = nullptr;
    Width = 0;
    Height = 0;
    bWindowTarget = false;
}

bool FRenderTargetResource::IsValid() const
{
    return Device != nullptr && Target.IsValid() && PrimaryPass.IsValid() && Width > 0 && Height > 0;
}

float FRenderTargetResource::GetAspectRatio() const
{
    return Height != 0 ? static_cast<float>(Width) / static_cast<float>(Height) : 0.0f;
}

bool FRenderTargetResource::Resize(uint32_t InWidth, uint32_t InHeight)
{
    if (!Target.IsValid() || InWidth == 0 || InHeight == 0)
    {
        return false;
    }

    // Preserve the description, but discard the non-owning attachment view after
    // resize: the backend may have destroyed and recreated the attachment object.
    FTextureDesc ColorDesc = ColorTexture.GetDesc();
    if (!Target->Resize(InWidth, InHeight))
    {
        return false;
    }

    Width = InWidth;
    Height = InHeight;
    ColorTexture.Destroy();

    IRHITexture* ColorAttachment = Target->GetColorTexture();
    if (ColorAttachment)
    {
        ColorDesc.Width = InWidth;
        ColorDesc.Height = InHeight;
        if (!ColorTexture.CreateExternal(ColorDesc, ColorAttachment))
        {
            return false;
        }
    }
    else if (!bWindowTarget)
    {
        return false;
    }

    return true;
}

TUniquePtr<FRenderPass> FRenderTargetResource::CreatePass(const char* DebugName)
{
    if (!Device)
    {
        return TUniquePtr<FRenderPass>();
    }

    TUniquePtr<IRHIPass> RHIPass = Device->CreatePass(DebugName ? DebugName : "RenderTargetPass");
    if (!RHIPass.IsValid())
    {
        return TUniquePtr<FRenderPass>();
    }

    return TUniquePtr<FRenderPass>(new FRenderPass(TUniquePtr<IRHIPass>(RHIPass.Release())));
}

void FRenderTargetResource::Clear()
{
    if (!IsValid())
    {
        return;
    }

    PrimaryPass->Begin(*this, GetRect());
    PrimaryPass->SetClearColor(ClearColor);
    PrimaryPass->Clear();
    PrimaryPass->End();
}
