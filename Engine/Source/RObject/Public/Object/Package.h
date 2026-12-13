#pragma once

#include "Object/Object.h"

// A package is an object-hierarchy root for a stable virtual namespace. It is
// deliberately independent of the module that contributed its contents: module
// identity remains lifetime metadata on FTypeInfo, while PackagePath is the
// engine-facing namespace used to identify reflected types and contained objects.
class RObject_API RPackage : public RObject
{
    DECLARE_INTRINSIC_CLASS(RPackage, RObject, "/Engine/RObject")

public:
    RPackage() : RObject(nullptr) {}

    const FString& GetPackagePath() const { return PackagePath; }

private:
    friend class FObjectRegistry;

    void SetPackagePath(const FString& InPackagePath) { PackagePath = InPackagePath; }

    FString PackagePath;
};
