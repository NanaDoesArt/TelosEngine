#include "Core.h"

class FRendererModule final : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Renderer] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Renderer] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRendererModule)
