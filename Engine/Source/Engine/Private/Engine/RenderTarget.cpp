#include "Engine/RenderTarget.h"

#include "RenderCore/RenderTargetResource.h"

FRenderTarget::FRenderTarget() = default;

FRenderTarget::~FRenderTarget() = default;

const FTexture* FRenderTarget::GetRenderTargetTexture() const
{
    return RenderTargetTexture;
}

const FTexture* FRenderTarget::GetShaderResourceTexture() const
{
    return GetRenderTargetTexture();
}

FRDGTextureRef FRenderTarget::GetRenderTargetTexture(FRDGBuilder& GraphBuilder) const
{
    const FTexture* Texture = GetRenderTargetTexture();
    if (!Texture)
        return nullptr;

    // The target owns this renderer texture. The graph only tracks its lifetime
    // and state; the target must remain alive through graph execution.
    return GraphBuilder.RegisterExternalTexture(
        *const_cast<FTexture*>(Texture),
        ERHIResourceState::ShaderResource,
        GetRenderTargetResource());
}

float FRenderTarget::GetDisplayGamma() const
{
    return GetEngineDisplayGamma();
}

float FRenderTarget::GetEngineDisplayGamma()
{
    return 2.2f;
}

float FRenderTarget::GetAspectRatio() const
{
    const FIntPoint Size = GetSizeXY();
    return Size.Y != 0
        ? static_cast<float>(Size.X) / static_cast<float>(Size.Y)
        : 0.0f;
}

FViewportRenderTarget::FViewportRenderTarget(
    FRenderTargetResource& InResource,
    const FLinearColor& InClearColor)
    : Resource(&InResource)
    , ClearColor(InClearColor)
{
    Initialize();
}

FViewportRenderTarget::~FViewportRenderTarget()
{
    Release();
    Resource = nullptr;
}

FIntPoint FViewportRenderTarget::GetSizeXY() const
{
    return Resource ? Resource->GetSize() : FIntPoint();
}

void FViewportRenderTarget::InitRHI()
{
    RenderTargetTexture = Resource ? Resource->GetColorTexture() : nullptr;
}

void FViewportRenderTarget::ReleaseRHI()
{
    RenderTargetTexture = nullptr;
}

bool FViewportRenderTarget::IsValid() const
{
    return Resource != nullptr && Resource->IsValid() && IsInitialized();
}
