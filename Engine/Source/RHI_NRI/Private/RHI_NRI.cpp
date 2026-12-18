// Module lifecycle for the NRI provider. The concrete backend feature is
// registered here when its IRHIDevice implementation is added.
#include "RHI_NRI.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

class FRHI_NRIModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_RHI_NRI] Module started.");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_RHI_NRI] Module shutting down.");
    }
};

IMPLEMENT_MODULE(FRHI_NRIModule)
