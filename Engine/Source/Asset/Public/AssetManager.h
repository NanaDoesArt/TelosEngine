#pragma once

#include "AssetAPI.h"
#include "Containers/Map.h"
#include "Object/Asset.h"
#include "Object/Package.h"
#include "Templates/WeakObjectPtr.h"

#include <type_traits>

// Synchronous content-asset discovery, persistence and lifetime management.
//
// A mounted RPackage supplies the virtual namespace and Outer for assets;
// each asset is stored as a versioned .tasset file beneath the mounted directory.
// The manager does not own mounted RPackage objects.
class Asset_API FAssetManager final
{
public:
    static FAssetManager& Get();

    FAssetManager(const FAssetManager&) = delete;
    FAssetManager& operator=(const FAssetManager&) = delete;

    // Maps a registered package namespace to a directory on disk. The directory
    // is created when it does not exist. Asset paths are relative to PackagePath.
    bool MountPackage(RPackage* Package, const FString& Directory, FString* OutError = nullptr);
    bool UnmountPackage(
        RPackage* Package,
        bool bUnloadAssets = false,
        FString* OutError = nullptr);
    bool IsPackageMounted(const RPackage* Package) const;

    // Saves the asset to its existing path, or assigns AssetPath on first save.
    // Renaming an asset is deliberately a separate operation and is not implicit.
    bool SaveAsset(RAsset* Asset, const FString& AssetPath, FString* OutError = nullptr);
    bool SaveAsset(RAsset* Asset, FString* OutError = nullptr);

    // Loads an asset by virtual path. RequiredBaseClass is a reflected class
    // contract; it must be RAsset or one of its subclasses.
    RAsset* LoadAsset(
        const FString& AssetPath,
        const FClassInfo* RequiredBaseClass = nullptr,
        FString* OutError = nullptr);

    template <typename TAsset>
    TAsset* LoadAsset(const FString& AssetPath, FString* OutError = nullptr)
    {
        static_assert(std::is_base_of_v<RAsset, TAsset>,
            "FAssetManager::LoadAsset<T>() requires an RAsset-derived type.");

        const FClassInfo* RequiredBaseClass =
            FObjectRegistry::Get().FindClass(TAsset::StaticClassName());
        if (!RequiredBaseClass)
        {
            if (OutError)
                *OutError = FString("The requested asset class is not registered.");
            return nullptr;
        }

        return Cast<TAsset>(LoadAsset(AssetPath, RequiredBaseClass, OutError));
    }

    RAsset* FindLoadedAsset(const FString& AssetPath) const;
    bool UnloadAsset(const FString& AssetPath);
    void UnloadAll();

private:
    FAssetManager() = default;

    struct FMountedPackage
    {
        TWeakObjectPtr<RPackage> Package;
        FString Directory;
    };

    const FMountedPackage* FindMountForAssetPath(
        const FString& AssetPath,
        FString& OutPackagePath,
        FString& OutRelativePath) const;

    TMap<FString, FMountedPackage> MountedPackages;
    TMap<FString, TWeakObjectPtr<RAsset>> LoadedAssets;
};
