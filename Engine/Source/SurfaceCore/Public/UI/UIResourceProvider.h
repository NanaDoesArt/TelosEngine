#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Math/IntPoint.h"

#include <cstdint>

// Decoded RGBA8 image data. Alpha is premultiplied, matching RmlUi's texture
// interface. RmlUi-generated font atlases do not pass through this structure.
struct FUITextureData
{
    FIntPoint Size;
    TArray<uint8_t> Pixels;
};

// Optional bridge to the host asset system. Paths are resolved by the provider;
// returning false from LoadFile lets the platform filesystem fallback run.
// Image files must be decoded by the provider into premultiplied RGBA8 pixels.
class SurfaceCore_API IUIResourceProvider
{
public:
    virtual ~IUIResourceProvider() = default;

    virtual bool LoadFile(const FString& Source, TArray<uint8_t>& OutData)
    {
        (void)Source;
        OutData.Empty();
        return false;
    }

    virtual bool LoadTexture(const FString& Source, FUITextureData& OutTexture) = 0;
};
