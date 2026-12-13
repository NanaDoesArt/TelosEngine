#pragma once

#include "Object/Object.h"

// A package is an object-hierarchy root for a stable virtual namespace. It is
// deliberately independent of the module that contributed its contents: module
// identity remains lifetime metadata on FTypeInfo, while PackagePath is the
// engine-facing namespace used to identify reflected types and contained objects.
class RObject_API RPackage : public RObject
{
public:
    using Super = RObject;
    using ThisClass = RPackage;

    RPackage() = default;

    static const char* StaticClassName() { return "RPackage"; }
    const char* GetClassName() const override { return StaticClassName(); }
    void* GetReflectionAddress() override { return static_cast<void*>(this); }

    const FString& GetPackagePath() const { return PackagePath; }

private:
    friend class FObjectRegistry;

    void SetPackagePath(const FString& InPackagePath) { PackagePath = InPackagePath; }

    FString PackagePath;
};
