#include "Core.h"

class FRenderCoreModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_RenderCore] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_RenderCore] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRenderCoreModule)
