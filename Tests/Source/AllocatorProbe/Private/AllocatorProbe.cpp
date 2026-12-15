#include "AllocatorProbe.h"
#include "Core.h"

class FAllocatorProbeModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Tests_AllocatorProbe] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Tests_AllocatorProbe] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FAllocatorProbeModule)

void ReleaseSharedPointerInProbeModule(TSharedPtr<FAllocatorProbeObject> Value)
{
    Value.Reset();
}

void DestroyRawObjectInProbeModule(FAllocatorProbeObject* Value)
{
    delete Value;
}
