// ==============================================================================
// MODULE BOILERPLATE - generated once by Templates/ModuleTemplate.cmake.
//
// A module lifecycle override belongs in this module-named source file.
// ==============================================================================
#include "Shaders.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RenderCore/ShaderProgramFactory.h"

IShaderProgramFactory& GetShaderProgramFactory();

class FShadersModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        if (!FModuleManager::Get().RegisterModularFeature(&GetShaderProgramFactory()))
        {
            TELOS_LOG(LogCore, Error, "[Engine_Shaders] Failed to register the shader-program provider.");
            return false;
        }

        TELOS_LOG(LogCore, Verbose, "[Engine_Shaders] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        // The module manager removes this module's feature registrations before
        // the module image is unloaded. No consumer may retain the borrowed pointer.
        TELOS_LOG(LogCore, Verbose, "[Engine_Shaders] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FShadersModule)
