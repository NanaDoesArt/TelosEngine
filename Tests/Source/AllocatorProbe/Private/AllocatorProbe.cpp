#include "AllocatorProbe.h"

void ReleaseSharedPointerInProbeModule(TSharedPtr<FAllocatorProbeObject> Value)
{
    Value.Reset();
}
