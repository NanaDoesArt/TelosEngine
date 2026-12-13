#include "RenderCore/RenderGraphResources.h"

FRDGResource::~FRDGResource() = default;

IPoolRenderTarget::~IPoolRenderTarget() = default;

FRDGBuilder::FRDGBuilder() = default;

FRDGBuilder::~FRDGBuilder()
{
    ReleaseAll();
}

FRDGTextureRef FRDGBuilder::CreateTexture(const FTextureDesc& Desc)
{
    if (!Desc.IsValid())
    {
        return nullptr;
    }

    Textures.Emplace(TUniquePtr<FRDGTexture>(new FRDGTexture(Desc)));
    return Textures[Textures.Num() - 1].Get();
}

void FRDGBuilder::ReleaseAll()
{
    Textures.Empty();
}
