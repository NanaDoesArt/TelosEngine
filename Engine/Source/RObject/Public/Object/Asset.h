#pragma once

#include "Object/Object.h"

#include "Asset.generated.h"

// Base class for persistent, addressable engine content.
//
// RAsset deliberately lives in RObject: asset instances use the same identity,
// construction, Outer ownership, reflection and object serialization as every
// other engine object. Discovery, package files and loading belong to the Asset
// module rather than the object runtime.
RCLASS(Abstract)
class RObject_API RAsset : public RObject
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

    RObject_API virtual void Serialize(FArchive& Ar) override;

private:
    friend class FAssetManager;

    void SetAssetPath(const FString& InAssetPath) { AssetPath = InAssetPath; }

    FString AssetPath;
};
