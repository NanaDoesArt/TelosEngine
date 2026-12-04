#include "Launch.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

class FLaunchModule : public IModuleInterface
{
public:
    EModuleLifetimePolicy GetLifetimePolicy() const override
    {
        return EModuleLifetimePolicy::Resident;
    }

    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Launch] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Launch] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FLaunchModule)
