#pragma once

#include "Content/SurfaceResourceProvider.h"

class FEngineSurfaceResourceProvider : public ISurfaceResourceProvider
{
public:
    explicit FEngineSurfaceResourceProvider(const FString& InContentDirectory);

    bool IsValid() const { return bValid; }

    bool LoadFile(const FString& Source, TArray<uint8_t>& OutData) override;
    bool LoadTexture(const FString& Source, FSurfaceTextureData& OutTexture) override;

private:
    bool ResolveContentFilePath(const FString& Source, FString& OutPath) const;
    bool ResolveProjectAssetPath(const FString& Source, FString& OutPath) const;

    FString ContentDirectory;
    bool bValid = false;
};
