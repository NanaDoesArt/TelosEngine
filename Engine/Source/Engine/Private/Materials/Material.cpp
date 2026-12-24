#include "Materials/Material.h"
#include "Materials/Shader.h"
#include "Materials/MaterialSerialization.h"

RShader* RMaterial::LoadShader(FString* OutError) const
{
    return Shader.Load<RShader>(OutError);
}

void RMaterial::GatherAssetDependencies(TArray<FString>& OutPaths) const
{
    Super::GatherAssetDependencies(OutPaths);
    if (!Shader.IsNull())
        OutPaths.Add(Shader.GetPath());
}

void RMaterial::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Shader;
    if (Ar.GetFormatVersion() != 2)
        SerializeMaterialPipelineState(Ar, PipelineState);
}
