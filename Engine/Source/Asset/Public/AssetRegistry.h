#pragma once

#include "AssetAPI.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/String.h"

struct FAssetData
{
    FString AssetPath;
    FString PackagePath;
    FString ClassPath;
    FString FilePath;
};

// Metadata-only index of addressable assets. Scanning reads the versioned asset
// envelope but does not construct objects or deserialize object graphs.
class Asset_API FAssetRegistry final
{
public:
    const FAssetData* FindAssetData(const FString& AssetPath) const;
    TArray<FAssetData> GetAssetsInPackage(const FString& PackagePath) const;
    int32_t GetAssetCount() const { return AssetsByPath.Num(); }

private:
    friend class FAssetManager;

    bool ScanPackage(
        const FString& PackagePath,
        const FString& Directory,
        FString* OutError = nullptr);
    bool RegisterAssetData(const FAssetData& AssetData, FString* OutError = nullptr);
    void UnregisterPackage(const FString& PackagePath);

    TMap<FString, FAssetData> AssetsByPath;
};
