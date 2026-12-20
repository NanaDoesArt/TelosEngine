#include "AssetReference.h"

#include "Serialization.h"

bool FAssetReference::Serialize(FArchive& Ar)
{
    Ar << AssetPath;
    return !Ar.IsError();
}
