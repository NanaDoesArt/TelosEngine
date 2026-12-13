#include "Engine.h"
#include "Object/Object.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

class FEngineModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Engine] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Engine] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FEngineModule)

REGISTER_MODULE_PACKAGE("/Engine/Engine")
