#include "Materials/MaterialInstance.h"
#include "Materials/MaterialSerialization.h"

void RMaterialInstance::GatherAssetDependencies(TArray<FString>& OutPaths) const
{
    Super::GatherAssetDependencies(OutPaths);
    if (!Parent.IsNull())
        OutPaths.Add(Parent.GetPath());
}

void RMaterialInstance::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Parent;
    if (Ar.GetFormatVersion() != 2)
    {
        Ar << bOverridesPipelineState;
        SerializeMaterialPipelineState(Ar, PipelineState);
    }
}
