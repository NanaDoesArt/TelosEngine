#pragma once

#include "EngineAPI.h"
#include "Materials/MaterialInterface.h"
#include "AssetReference.h"
#include "RenderCore/RenderState.h"

#include "MaterialInstance.generated.h"

// A material instance is a lightweight authored override layer. It references
// its parent by asset path so parent materials remain independently addressable
// and are not folded into the instance's serialized object graph.
RCLASS()
class Engine_API RMaterialInstance : public RMaterialInterface
{
    GENERATED()

public:
    const FAssetReference& GetParent() const { return Parent; }
    void SetParent(const FAssetReference& InParent) { Parent = InParent; }
    void SetParentPath(const FString& InParentPath) { Parent.SetPath(InParentPath); }

    RMaterialInterface* LoadParent(FString* OutError = nullptr) const
    {
        return Parent.Load<RMaterialInterface>(OutError);
    }

    void GatherAssetDependencies(TArray<FString>& OutPaths) const override;

    void SetPipelineStateOverride(const FRenderPipelineState& InState)
    {
        PipelineState = InState;
        bOverridesPipelineState = true;
    }
    void ClearPipelineStateOverride() { bOverridesPipelineState = false; }
    bool HasPipelineStateOverride() const { return bOverridesPipelineState; }
    const FRenderPipelineState& GetPipelineStateOverride() const { return PipelineState; }

    void Serialize(FArchive& Ar) override;

private:
    RPROPERTY()
    FAssetReference Parent;

    bool bOverridesPipelineState = false;
    FRenderPipelineState PipelineState;
};
