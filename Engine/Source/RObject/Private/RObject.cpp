#include "RObject.h"

#include "Core.h"
#include "Modules/ModuleManager.h"
#include "Modules/ModuleStartup.h"
#include "ObjectRuntime.h"
#include "ReflectionRegistry.h"

namespace
{
    // The object runtime is engine infrastructure, not a module lifecycle
    // implementation. Register this narrow initialization task with the
    // generated module wrapper; the module manager still owns its lifetime.
    bool InitializeRObjectModule(const FString& ModuleName)
    {
        TELOS_LOG(
            LogCore,
            Info,
            "[Engine_RObject] Initializing object runtime..."
        );

        // Install built-in value types before automatic class contributions
        // are registered by the generated wrapper.
        FReflectionRegistry::Get();

        return RegisterObjectRuntime(ModuleName.CStr());
    }

    REGISTER_MODULE_STARTUP(InitializeRObjectModule)
}
