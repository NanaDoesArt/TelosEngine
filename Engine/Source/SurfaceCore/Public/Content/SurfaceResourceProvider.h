#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Math/IntPoint.h"
#include "Rendering/SurfaceTextureSampling.h"
#include "SurfaceCoreLimits.h"

#include <cstdint>

struct FSurfaceTextureData
{
    FIntPoint Size;
    TArray<uint8_t> Pixels;
    ESurfaceTextureSampling Sampling = ESurfaceTextureSampling::Linear;
};

// Host asset bridge. Implementations may resolve package paths and decode raster
// resources to premultiplied RGBA8. File loads are limited to 64 MiB by SurfaceCore.
// When a provider is installed, it is authoritative: a failed lookup is not retried
// through the process filesystem. The runtime only uses its development filesystem
// fallback when no provider has been installed. The provider is borrowed and must
// remain alive until all SurfaceCore contexts have been destroyed.
class SurfaceCore_API ISurfaceResourceProvider
{
public:
    virtual ~ISurfaceResourceProvider() = default;

    virtual bool LoadFile(const FString& Source, TArray<uint8_t>& OutData)
    {
        (void)Source;
        OutData.Empty();
        return false;
    }

    virtual bool LoadTexture(const FString& Source, FSurfaceTextureData& OutTexture) = 0;
};
