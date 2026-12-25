#include "Core.h"

class FGameModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Game_Game] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Game_Game] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FGameModule)
