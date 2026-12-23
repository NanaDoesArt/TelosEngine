#include "Materials/Shader.h"

void RShader::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << SourcePath;
    Ar << VertexEntryPoint;
    Ar << FragmentEntryPoint;
    Ar << ComputeEntryPoint;
}
