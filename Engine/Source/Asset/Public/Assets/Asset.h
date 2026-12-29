#pragma once

#include "AssetAPI.h"
#include "Object/Object.h"

#include "Asset.generated.h"

// Base class for persistent, addressable engine content.
//
// RAsset is the common reflected base for persistent, addressable content.
// The Asset module owns the complete asset domain; RObject remains a generic
// object runtime and does not need to know about assets.
RCLASS(Abstract)
class Asset_API RAsset : public RObject
{
    GENERATED()

public:
    RAsset() = default;

    // Virtual content path assigned by FAssetManager. This is distinct from
    // PersistentID: the path identifies the asset, while PersistentID identifies
    // this particular serialized object instance.
    const FString& GetAssetPath() const { return AssetPath; }
    bool HasAssetPath() const { return !AssetPath.IsEmpty(); }

    // Returns the package namespace that owns this asset, if it is package-owned.
    RPackage* GetPackage() const;

    // Enumerates path-backed asset dependencies owned by this asset. Dependencies
    // are loaded explicitly by FAssetManager; this does not pin or load them itself.
    virtual void GatherAssetDependencies(TArray<FString>&) const {}

    virtual void Serialize(FArchive& Ar) override;

private:
    friend class FAssetManager;

    void SetAssetPath(const FString& InAssetPath) { AssetPath = InAssetPath; }

    FString AssetPath;
};
