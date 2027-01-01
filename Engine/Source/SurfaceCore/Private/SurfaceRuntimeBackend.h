#pragma once

#include "Content/SurfaceContext.h"
#include "Content/SurfaceResourceProvider.h"
#include "Content/SurfacePlatformServices.h"
#include "Templates/SmartPointer.h"

// Private provider contract behind FSurfaceRuntime. This interface is deliberately
// independent of RmlUi, Application, and RenderCore; replacing the content backend
// changes only the provider factory selected by SurfaceRuntime.cpp.
class ISurfaceRuntimeBackend
{
public:
    virtual ~ISurfaceRuntimeBackend() = default;

    virtual bool Initialize() = 0;
    virtual void Shutdown() = 0;
    virtual bool IsInitialized() const = 0;

    virtual ISurfaceContext* CreateContext(const FSurfaceContextDesc& Desc) = 0;
    virtual bool DestroyContext(ISurfaceContext& Context) = 0;
    virtual bool CollectReleasedResources(FSurfaceDrawList& OutReleasedResources) = 0;

    virtual void SetResourceProvider(ISurfaceResourceProvider* Provider) = 0;
    virtual void SetPlatformServices(ISurfacePlatformServices* Services) = 0;
    virtual bool LoadFontFace(const FString& Path, bool bFallback) = 0;
};

// The selected backend factory is internal to SurfaceCore. RmlUi is currently
// selected here; alternative implementations can provide the same contract.
TUniquePtr<ISurfaceRuntimeBackend> CreateRmlUISurfaceRuntimeBackend();
