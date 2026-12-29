#include "Materials/Shader.h"
#include "Serialization.h"

void RShader::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << SourcePath;
    Ar << VertexEntryPoint;
    Ar << FragmentEntryPoint;
    Ar << ComputeEntryPoint;
}
