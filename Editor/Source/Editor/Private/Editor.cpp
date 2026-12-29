#include "Editor.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

class FEditorModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Editor_Editor] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Editor_Editor] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FEditorModule)
