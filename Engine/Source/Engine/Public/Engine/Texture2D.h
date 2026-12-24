#pragma once

#include "EngineAPI.h"
#include "Assets/Asset.h"
#include "RenderCore/Texture.h"
#include "Templates/SmartPointer.h"

#include "Texture2D.generated.h"

#include <cstdint>

// Addressable 2D image asset. CPU pixels are the persistent source of truth;
// FTexture2D is a device-owned runtime resource rebuilt on demand.
RCLASS()
class Engine_API RTexture2D : public RAsset
{
    GENERATED()

public:
    RTexture2D() = default;
    ~RTexture2D() override;

    bool SetSourceData(
        uint32_t Width,
        uint32_t Height,
        EPixelFormat Format,
        const void* Pixels,
        uint32_t PixelDataSize);

    bool InitializeResource(FRenderDevice& Device);
    void ReleaseResource();

    bool HasSourceData() const { return !SourcePixels.IsEmpty(); }
    bool IsResourceValid() const { return Texture.IsValid() && Texture->IsValid(); }

    uint32_t GetWidth() const { return Width; }
    uint32_t GetHeight() const { return Height; }
    EPixelFormat GetFormat() const { return Format; }
    const TArray<uint8_t>& GetSourcePixels() const { return SourcePixels; }

    TSharedPtr<FTexture> GetTextureResourceOwner() const { return Texture; }
    FTexture2D* GetTextureResource() const { return Texture.Get(); }

    void Serialize(FArchive& Ar) override;

private:
    uint32_t Width = 0;
    uint32_t Height = 0;
    EPixelFormat Format = EPixelFormat::RGBA8;
    TArray<uint8_t> SourcePixels;
    TSharedPtr<FTexture2D> Texture;
};
