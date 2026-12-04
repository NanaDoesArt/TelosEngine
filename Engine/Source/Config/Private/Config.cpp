#include "Config.h"
#include "Core.h"

class FConfigModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Config] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Config] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FConfigModule)
