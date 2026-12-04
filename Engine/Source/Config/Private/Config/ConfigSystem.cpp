#include "Config/ConfigSystem.h"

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
