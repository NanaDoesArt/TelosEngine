#pragma once

#include "RenderCoreAPI.h"

// ==============================================================================
// Base for renderer-owned resources.
//
// A render resource is created on the game thread but initialized and released on
// the render thread. The lifecycle is split so callers never touch backend objects
// directly: Initialize()/Release() are the public entry points, InitRHI()/ReleaseRHI()
// are the backend-facing halves implemented by concrete resources.
// ==============================================================================
class RenderCore_API FRenderResource
{
public:
    virtual ~FRenderResource();

    FRenderResource(const FRenderResource&) = delete;
    FRenderResource& operator=(const FRenderResource&) = delete;

    bool IsInitialized() const { return bInitialized; }

    void Initialize();
    void Release();

protected:
    FRenderResource() = default;

    virtual void InitRHI() {}
    virtual void ReleaseRHI() {}

private:
    bool bInitialized = false;
};
