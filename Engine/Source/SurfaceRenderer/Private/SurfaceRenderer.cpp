#include "Core.h"

class FSurfaceRendererModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_SurfaceRenderer] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_SurfaceRenderer] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FSurfaceRendererModule)
