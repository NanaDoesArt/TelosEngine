#pragma once

#include "AssetAPI.h"
#include "Containers/String.h"
#include "Serialization/Archive.h"
#include "AssetManager.h"

#include "AssetReference.generated.h"

// A path-backed reference to content. Unlike an RObject pointer, this does
// not make the target part of the referring object's serialized object graph
// and does not keep the target loaded.
//
// The reference is intentionally not templated: one reflected value type can
// be used by assets of every class. Call Load<TAsset>() at the use site when a
// concrete type is required.
RSTRUCT()
struct Asset_API FAssetReference
{
    GENERATED()

public:
    FAssetReference() = default;
    explicit FAssetReference(const FString& InAssetPath)
        : AssetPath(InAssetPath)
    {
    }

    const FString& GetPath() const { return AssetPath; }
    bool IsNull() const { return AssetPath.IsEmpty(); }
    void Reset() { AssetPath.Empty(); }
    void SetPath(const FString& InAssetPath) { AssetPath = InAssetPath; }

    RAsset* Load(FString* OutError = nullptr) const
    {
        return AssetPath.IsEmpty() ? nullptr :
            FAssetManager::Get().LoadAsset(AssetPath, nullptr, OutError);
    }

    template <typename TAsset>
    TAsset* Load(FString* OutError = nullptr) const
    {
        static_assert(std::is_base_of_v<RAsset, TAsset>,
            "FAssetReference::Load<T>() requires an RAsset-derived type.");
        return AssetPath.IsEmpty() ? nullptr :
            FAssetManager::Get().LoadAsset<TAsset>(AssetPath, OutError);
    }

    bool Serialize(FArchive& Ar)
    {
        Ar << AssetPath;
        return !Ar.IsError();
    }

private:
    RPROPERTY()
    FString AssetPath;
};
