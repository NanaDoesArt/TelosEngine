#pragma once

#include "EngineAPI.h"
#include "Assets/Asset.h"

#include "Shader.generated.h"

// Logical shader asset referenced by authored materials. It describes entry
// points in source content; compiled backend programs remain derived runtime data
// and are never serialized into the asset.
RCLASS()
class Engine_API RShader : public RAsset
{
    GENERATED()

public:
    const FString& GetSourcePath() const { return SourcePath; }
    const FString& GetVertexEntryPoint() const { return VertexEntryPoint; }
    const FString& GetFragmentEntryPoint() const { return FragmentEntryPoint; }
    const FString& GetComputeEntryPoint() const { return ComputeEntryPoint; }

    void SetSourcePath(const FString& Value) { SourcePath = Value; }
    void SetVertexEntryPoint(const FString& Value) { VertexEntryPoint = Value; }
    void SetFragmentEntryPoint(const FString& Value) { FragmentEntryPoint = Value; }
    void SetComputeEntryPoint(const FString& Value) { ComputeEntryPoint = Value; }

    bool IsCompute() const { return !ComputeEntryPoint.IsEmpty(); }
    bool IsGraphics() const
    {
        return !SourcePath.IsEmpty()
            && !VertexEntryPoint.IsEmpty()
            && !FragmentEntryPoint.IsEmpty()
            && ComputeEntryPoint.IsEmpty();
    }

    void Serialize(FArchive& Ar) override;

private:
    RPROPERTY()
    FString SourcePath;

    RPROPERTY()
    FString VertexEntryPoint;

    RPROPERTY()
    FString FragmentEntryPoint;

    RPROPERTY()
    FString ComputeEntryPoint;
};
