#pragma once

#include "SurfaceCoreAPI.h"
#include "Content/SurfaceContext.h"
#include "Templates/SmartPointer.h"

class ISurfaceResourceProvider;
class ISurfacePlatformServices;
class FSurfaceRuntimeImpl;

// Owns the provider-backed content runtime. The selected implementation is private
// to SurfaceCore; callers only interact with engine-owned Surface contracts.
class SurfaceCore_API FSurfaceRuntime
{
public:
    FSurfaceRuntime();
    ~FSurfaceRuntime();

    FSurfaceRuntime(const FSurfaceRuntime&) = delete;
    FSurfaceRuntime& operator=(const FSurfaceRuntime&) = delete;
    FSurfaceRuntime(FSurfaceRuntime&&) = delete;
    FSurfaceRuntime& operator=(FSurfaceRuntime&&) = delete;

    bool Initialize();
    void Shutdown();
    bool IsInitialized() const;

    ISurfaceContext* CreateContext(const FSurfaceContextDesc& Desc);
    bool DestroyContext(ISurfaceContext& Context);

    // Drains GPU resource handles retired by destroyed documents or contexts.
    // Call during frame rendering so the renderer can release them on its owning thread.
    bool CollectReleasedResources(FSurfaceDrawList& OutReleasedResources);

    // Install before creating contexts; the borrowed provider cannot be replaced
    // while any context is alive.
    void SetResourceProvider(ISurfaceResourceProvider* Provider);
    void SetPlatformServices(ISurfacePlatformServices* Services);
    bool LoadFontFace(const FString& Path, bool bFallback = false);

private:
    TUniquePtr<FSurfaceRuntimeImpl> Impl;
};
