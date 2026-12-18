// Module lifecycle for the LLGL provider. The concrete backend feature is
// registered here when its IRHIDevice implementation is added.
#include "RHI_LLGL.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

class FRHI_LLGLModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_RHI_LLGL] Module started.");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_RHI_LLGL] Module shutting down.");
    }
};

IMPLEMENT_MODULE(FRHI_LLGLModule)
