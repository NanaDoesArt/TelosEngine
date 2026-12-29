#include "Config.h"
#include "Core.h"

class FConfigModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        if (!FConfigSystem::Create())
        {
            TELOS_LOG(LogCore, Error, "[Engine_Config] Failed to create the configuration service.");
            return false;
        }

        TELOS_LOG(LogCore, Verbose, "[Engine_Config] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        FConfigSystem::Destroy();
        TELOS_LOG(LogCore, Verbose, "[Engine_Config] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FConfigModule)
