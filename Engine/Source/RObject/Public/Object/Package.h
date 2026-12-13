#pragma once
#include "Object.h"

class RObject_API RPackage : public RObject
{
public:
    DECLARE_CASTED_CLASS_INTRINSIC_NO_CTOR(RPackage, RObject, CLASS_Transient, "/Script/CoreUObject", CASTCLASS_RPackage)

private:
    uint32 PackageFlagsPrivate;          // PKG_CompiledIn, PKG_Dirty, PKG_Cooked, etc.
    FName FileName;                      // Disk filename if loaded from/saved to disk
    FLinkerLoad* LinkerLoad;             // Active loader while deserializing from disk
    TUniquePtr<FPackageId> PackageId;    // Zen / IoStore package identifier
    FCustomVersionContainer CustomVersions;
    bool bDirty;                         // Modified in editor since last save
    // ... timestamp, world tile info, localization ID ...

    public:
    RPackage(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
    void SetPackageFlags(uint32 NewFlags);
    void ClearPackageFlags(uint32 NewFlags);
    bool HasAnyPackageFlags(uint32 FlagsToCheck) const;
    bool IsDirty() const { return bDirty; }
    // ...
};
