#include "AllocatorProbe.h"

void ReleaseSharedPointerInProbeModule(TSharedPtr<FAllocatorProbeObject> Value)
{
    Value.Reset();
}

void DestroyRawObjectInProbeModule(FAllocatorProbeObject* Value)
{
    delete Value;
}
