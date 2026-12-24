#include "Materials/Material.h"
#include "Materials/Shader.h"
#include "Materials/MaterialSerialization.h"

RShader* RMaterial::LoadShader(FString* OutError) const
{
    return Shader.Load<RShader>(OutError);
}

void RMaterial::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Shader;
    SerializeMaterialPipelineState(Ar, PipelineState);
}
