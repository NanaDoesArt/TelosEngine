#include "Assets/Asset.h"

#include "Core.h"
#include "Modules/ModuleInterface.h"
#include "Object/Package.h"
#include "Serialization.h"

RPackage* RAsset::GetPackage() const
{
    return GetTypedOuter<RPackage>();
}

void RAsset::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << AssetPath;
}

class FAssetModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Asset] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Asset] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FAssetModule)
