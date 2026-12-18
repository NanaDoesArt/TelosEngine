#include "Core.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "BGFX/BGFXBackend.h"

namespace
{
    FBGFXBackend GBGFXBackend;
}

class FRHI_BGFXModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        if (!FModuleManager::Get().RegisterModularFeature(&GBGFXBackend))
        {
            TELOS_LOG(LogCore, Error,
                "[Engine_RHI_BGFX] Failed to register the BGFX RHI backend.");
            return false;
        }

        TELOS_LOG(LogCore, Info, "[Engine_RHI_BGFX] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        // FModuleManager removes this module's feature registrations before
        // invoking ShutdownModule, so no backend pointer survives the module.
        TELOS_LOG(LogCore, Info, "[Engine_RHI_BGFX] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRHI_BGFXModule)
