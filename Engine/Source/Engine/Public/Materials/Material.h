#pragma once

#include "EngineAPI.h"
#include "Materials/MaterialInterface.h"
#include "AssetReference.h"

class RShader;

#include "Material.generated.h"

// Authored material asset. A material selects the shader asset that implements
// its rendering behavior; parameter defaults and render-state overrides are
// layered on this asset in subsequent material-system stages.
RCLASS()
class Engine_API RMaterial : public RMaterialInterface
{
    GENERATED()

public:
    const FAssetReference& GetShader() const { return Shader; }
    void SetShader(const FAssetReference& InShader) { Shader = InShader; }
    void SetShaderPath(const FString& InShaderPath) { Shader.SetPath(InShaderPath); }

    RShader* LoadShader(FString* OutError = nullptr) const;

    void Serialize(FArchive& Ar) override;

private:
    RPROPERTY()
    FAssetReference Shader;
};
