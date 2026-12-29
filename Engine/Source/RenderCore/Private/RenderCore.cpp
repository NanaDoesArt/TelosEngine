#include "Core.h"
#include "RenderCore/ShaderProgramFactory.h"

const char* IShaderProgramFactory::GetModularFeatureName()
{
    return "ShaderProgramFactory";
}

IShaderProgramFactory::~IShaderProgramFactory() = default;

class FRenderCoreModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_RenderCore] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_RenderCore] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRenderCoreModule)
