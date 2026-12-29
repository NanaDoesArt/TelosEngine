#include "SurfaceCore.h"

#include "Core.h"
#include "Modules/ModuleInterface.h"

class FSurfaceCoreModule final : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_SurfaceCore] Module started.");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_SurfaceCore] Module shutting down.");
    }
};

IMPLEMENT_MODULE(FSurfaceCoreModule)
