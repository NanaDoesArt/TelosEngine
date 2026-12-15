#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RenderCore/ShaderProgramFactory.h"

IShaderProgramFactory& GetShaderProgramFactory();

class FShadersModule final : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        return FModuleManager::Get().RegisterModularFeature<IShaderProgramFactory>(
            &GetShaderProgramFactory());
    }
};

IMPLEMENT_MODULE(FShadersModule)
