#include "Materials/Material.h"

void RMaterial::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Shader;
}
