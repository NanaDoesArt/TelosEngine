#pragma once

#include "EngineAPI.h"
#include "Materials/MaterialInterface.h"
#include "AssetReference.h"
#include "RenderCore/RenderState.h"

class RShader;

#include "Material.generated.h"

// Authored base material. It owns shader selection, parameter defaults and the
// backend-neutral pipeline state inherited by its material instances.
RCLASS()
class Engine_API RMaterial : public RMaterialInterface
{
    GENERATED()

public:
    const FAssetReference& GetShader() const { return Shader; }
    void SetShader(const FAssetReference& InShader) { Shader = InShader; }
    void SetShaderPath(const FString& InShaderPath) { Shader.SetPath(InShaderPath); }

    RShader* LoadShader(FString* OutError = nullptr) const;

    void GatherAssetDependencies(TArray<FString>& OutPaths) const override;

    void SetPipelineState(const FRenderPipelineState& InState) { PipelineState = InState; }
    const FRenderPipelineState& GetPipelineState() const { return PipelineState; }

    void Serialize(FArchive& Ar) override;

private:
    RPROPERTY()
    FAssetReference Shader;

    FRenderPipelineState PipelineState;
};
