#pragma once

#include "RenderCoreAPI.h"
#include "Containers/Array.h"
#include "RenderCore/Texture.h"
#include "Templates/SmartPointer.h"

// ==============================================================================
// Render-graph resources.
//
// The render dependency graph sits below game-facing render targets. Scene and
// Surface code describes work in terms of RDG textures and pooled render targets;
// the graph decides when the backend texture is created, aliased, and released.
//
// This slice provides the resource vocabulary and ownership contracts. Pass
// scheduling and aliasing are intentionally not implemented yet.
// ==============================================================================
class RenderCore_API FRDGResource
{
public:
    virtual ~FRDGResource();

    FRDGResource(const FRDGResource&) = delete;
    FRDGResource& operator=(const FRDGResource&) = delete;

protected:
    FRDGResource() = default;
};

// A transient texture owned by one render graph execution. A strong reference is
// valid only while the graph is executing.
class RenderCore_API FRDGTexture final : public FRDGResource
{
public:
    explicit FRDGTexture(const FTextureDesc& InDesc)
        : Desc(InDesc)
    {
    }

    const FTextureDesc& GetDesc() const { return Desc; }

private:
    FTextureDesc Desc;
};

using FRDGTextureRef = FRDGTexture*;

// A persistent, reference-counted render target returned by the pool. Unlike an
// RDG texture, it survives graph execution and can be reused by later frames.
class RenderCore_API IPoolRenderTarget
{
public:
    virtual ~IPoolRenderTarget();

    IPoolRenderTarget(const IPoolRenderTarget&) = delete;
    IPoolRenderTarget& operator=(const IPoolRenderTarget&) = delete;

    virtual const FTextureDesc& GetDesc() const = 0;
    virtual FTexture* GetTexture() = 0;
    virtual const FTexture* GetTexture() const = 0;

protected:
    IPoolRenderTarget() = default;
};

// ==============================================================================
// Render graph builder.
//
// The builder owns the transient resources it creates. This slice only tracks
// texture lifetime; pass scheduling, aliasing, and backend realization arrive with
// the render-graph executor. Keeping the builder here lets render-target code ask
// for an RDG-visible texture without learning what the graph will do with it.
// ==============================================================================
class RenderCore_API FRDGBuilder
{
public:
    FRDGBuilder();
    ~FRDGBuilder();

    FRDGBuilder(const FRDGBuilder&) = delete;
    FRDGBuilder& operator=(const FRDGBuilder&) = delete;

    // Transient texture owned by this graph. The returned reference is valid until
    // ReleaseAll() or the builder is destroyed.
    FRDGTextureRef CreateTexture(const FTextureDesc& Desc);

    void ReleaseAll();

    int32_t GetNumTextures() const { return Textures.Num(); }

private:
    TArray<TUniquePtr<FRDGTexture>> Textures;
};
