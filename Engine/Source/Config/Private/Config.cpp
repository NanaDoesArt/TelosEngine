#include "Config.h"
#include "Config/ConfigSystem.h"
#include "Core.h"
#include "Modules/ModuleInterface.h"

FConfigSystem& FConfigSystem::Get()
{
    static FConfigSystem Instance;
    return Instance;
}

bool FConfigSystem::LoadFromFile(const FString& Path, FString* OutError)
{
    FConfigFile Loaded;
    if (!FConfigFile::LoadFromFile(Path, Loaded, OutError))
    {
        Reset();
        return false;
    }
    File = std::move(Loaded);
    LoadedPath = Path;
    bLoaded = true;
    return true;
}

void FConfigSystem::Reset()
{
    File = FConfigFile{};
    LoadedPath.Empty();
    bLoaded = false;
}

class FConfigModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Config] Module started!");
        return true;
    }
    void ShutdownModule() override
    {
        FConfigSystem::Get().Reset();
        TELOS_LOG(LogCore, Info, "[Engine_Config] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FConfigModule)
