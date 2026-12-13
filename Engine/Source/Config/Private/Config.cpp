#include "Config.h"
#include "Core.h"
#include "Config/ConfigSystem.h"

Config_API FConfigSystem& GConfig = FConfigSystem::Get();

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
        GConfig.Reset();
        TELOS_LOG(LogCore, Info, "[Engine_Config] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FConfigModule)
