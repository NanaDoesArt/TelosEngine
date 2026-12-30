#pragma once

#include "AssetAPI.h"
#include "AssetRegistry.h"
#include "Containers/Map.h"
#include "Assets/Asset.h"
#include "Object/Package.h"
#include "Templates/WeakObjectPtr.h"
#include "Templates/SharedObjectPtr.h"

#include <type_traits>

// Synchronous content-asset discovery, persistence and lifetime management.
//
// A mounted content package supplies the virtual namespace and Outer for assets.
// Each mount owns an RPackage root independently of module package roots; its
// assets are stored as versioned .tasset files beneath the mounted directory.
class Asset_API FAssetManager final
{
public:
    // Virtual package namespace mounted to the current runtime project's
    // Content/ directory. It is intentionally neutral: projects are not
    // necessarily games.
    static constexpr const char* ProjectContentPackagePath = "/Project";

    static FAssetManager& Get();

    FAssetManager(const FAssetManager&) = delete;
    FAssetManager& operator=(const FAssetManager&) = delete;

    // Mounts a virtual content namespace to a directory on disk. The manager
    // creates and owns an independent RPackage root for this content namespace.
    // The directory is created when it does not exist. Asset paths are relative
    // to PackagePath, e.g. /Game/Models/Chair -> <Directory>/Models/Chair.tasset.
    bool MountPackage(
        const FString& PackagePath,
        const FString& Directory,
        FString* OutError = nullptr);
    bool UnmountPackage(
        const FString& PackagePath,
        bool bUnloadAssets = false,
        FString* OutError = nullptr);
    bool IsPackageMounted(const FString& PackagePath) const;

    // Rebuilds the metadata index after external tools add, remove or replace
    // asset files in a mounted package.
    bool RefreshPackage(const FString& PackagePath, FString* OutError = nullptr);
    const FAssetRegistry& GetAssetRegistry() const { return AssetRegistry; }

    // Creates an unsaved asset instance under the mounted content package.
    // The asset path is assigned immediately; the caller populates its data and
    // calls SaveAsset() when it is ready.
    RAsset* CreateAsset(
        const FString& AssetPath,
        const FClassInfo* AssetClass,
        FString* OutError = nullptr);

    template <typename TAsset>
    TAsset* CreateAsset(const FString& AssetPath, FString* OutError = nullptr)
    {
        static_assert(std::is_base_of_v<RAsset, TAsset>,
            "FAssetManager::CreateAsset<T>() requires an RAsset-derived type.");

        const FClassInfo* AssetClass =
            FObjectRegistry::Get().FindClass(TAsset::StaticClassName());
        if (!AssetClass)
        {
            if (OutError)
                *OutError = FString("The requested asset class is not registered.");
            return nullptr;
        }

        return Cast<TAsset>(CreateAsset(AssetPath, AssetClass, OutError));
    }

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

    // Loads the transitive path-backed dependency closure of Root and returns
    // object-aware pins for Root and every dependency. Keep OutClosure alive for
    // as long as callers need the loaded asset objects; release/destroy it on the
    // Game Thread to permit ordinary asset unload again. Cycles and duplicate
    // paths are handled.
    bool LoadDependencyClosure(
        RAsset* Root,
        TArray<TSharedObjectPtr<RAsset>>& OutClosure,
        FString* OutError = nullptr);

    bool UnloadAsset(const FString& AssetPath);
    void UnloadAll();

private:
    FAssetManager() = default;

    struct FMountedPackage
    {
        TWeakObjectPtr<RPackage> Package;
        FString Directory;
        bool bUsesContentStore = false;
    };

    const FMountedPackage* FindMountForAssetPath(
        const FString& AssetPath,
        FString& OutPackagePath,
        FString& OutRelativePath) const;
    bool HasAssetsInPackage(const RPackage* Package) const;
    bool HasExternalObjectReferences(const RAsset* Asset) const;
    bool HasExternalReferencesToPackage(const RPackage* Package) const;
    void IndexLoadedAssetsInMountedPackages();

    FAssetRegistry AssetRegistry;
    TMap<FString, FMountedPackage> MountedPackages;
    TMap<FString, TWeakObjectPtr<RAsset>> LoadedAssets;
};
