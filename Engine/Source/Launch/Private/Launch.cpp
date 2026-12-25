#include "Launch.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

class FLaunchModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Launch] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Launch] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FLaunchModule)
