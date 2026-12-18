// ==============================================================================
// MODULE BOILERPLATE - generated once by Templates/ModuleTemplate.cmake.
//
// The RHI module entry point owns registration and module lifetime only.
// Device discovery and construction live in RHIDevice.cpp; API providers live
// alongside their private backend adapters.
// ==============================================================================
#include "RHI.h"
#include "Core.h"
#include "Backends/NRI/NriBackend.h"

namespace
{
    FNriBackend GNriBackend;
}

class FRHIModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        if (!FModuleManager::Get().RegisterModularFeature(&GNriBackend))
        {
            TELOS_LOG(LogCore, Error, "[Engine_RHI] Failed to register the NRI RHI backend.");
            return false;
        }

        TELOS_LOG(LogCore, Info, "[Engine_RHI] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_RHI] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRHIModule)
