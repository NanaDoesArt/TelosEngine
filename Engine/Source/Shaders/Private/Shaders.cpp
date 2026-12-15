// ==============================================================================
// MODULE BOILERPLATE - generated once by Templates/ModuleTemplate.cmake.
//
// A module lifecycle override belongs in this module-named source file.
// ==============================================================================
#include "Shaders.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

class FShadersModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Shaders] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Shaders] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FShadersModule)
