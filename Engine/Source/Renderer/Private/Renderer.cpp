#include "Core.h"

class FRendererModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Renderer] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Renderer] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRendererModule)
