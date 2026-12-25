#include "RObject.h"

#include "Core.h"
#include "ObjectRuntime.h"
#include "ReflectionRegistry.h"

class FRObjectModule : public IModuleInterface
{
public:
    bool PrepareModule() override
    {
        // Install built-in value types before automatic class contributions
        // are registered by the generated wrapper.
        FReflectionRegistry::Get();

        TELOS_LOG(LogCore, Info, "[Engine_RObject] Initializing object runtime...");
        return RegisterObjectRuntime(TELOS_CURRENT_MODULE_NAME);
    }

    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_RObject] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_RObject] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRObjectModule)
