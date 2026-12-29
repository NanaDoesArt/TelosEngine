#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Math/IntPoint.h"

#include <cstdint>

struct FSurfaceTextureData
{
    FIntPoint Size;
    TArray<uint8_t> Pixels;
};

// Host asset bridge. Implementations may resolve package paths and decode raster
// resources to premultiplied RGBA8. Returning false from LoadFile allows the
// runtime's filesystem fallback to be used.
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
