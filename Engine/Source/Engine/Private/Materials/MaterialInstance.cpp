#include "Materials/MaterialInstance.h"
#include "Materials/MaterialSerialization.h"

void RMaterialInstance::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Parent;
    Ar << bOverridesPipelineState;
    SerializeMaterialPipelineState(Ar, PipelineState);
}
