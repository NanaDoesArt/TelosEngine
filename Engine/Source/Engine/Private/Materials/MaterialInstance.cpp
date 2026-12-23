#include "Materials/MaterialInstance.h"

void RMaterialInstance::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Parent;
}
