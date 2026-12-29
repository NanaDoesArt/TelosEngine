#pragma once

#include <memory>

class ISurfaceResourceProvider;

// Opaque adapters for RmlUi system and file interfaces. No RmlUi declarations
// escape these wrappers or their private implementation files.
class FRmlUISystemInterface
{
public:
    FRmlUISystemInterface();
    ~FRmlUISystemInterface();
    void* GetInterface() const;

private:
    struct FImpl;
    std::unique_ptr<FImpl> Impl;
};

class FRmlUIFileInterface
{
public:
    FRmlUIFileInterface();
    ~FRmlUIFileInterface();
    void* GetInterface() const;
    void SetResourceProvider(ISurfaceResourceProvider* Provider);

private:
    struct FImpl;
    std::unique_ptr<FImpl> Impl;
};
