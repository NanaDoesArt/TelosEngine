#include "Core.h"

class FRenderTestModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[RenderTest_RenderTest] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[RenderTest_RenderTest] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRenderTestModule)
