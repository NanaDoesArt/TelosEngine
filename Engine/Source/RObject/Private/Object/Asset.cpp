#include "Object/Asset.h"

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
