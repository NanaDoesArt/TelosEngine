#pragma once

#include "Containers/String.h"

#include <memory>

class ISurfaceResourceProvider;
class ISurfacePlatformServices;

// Opaque adapters for RmlUi system and file interfaces. No RmlUi declarations
// escape these wrappers or their private implementation files.
class FRmlUISystemInterface
{
public:
    FRmlUISystemInterface();
    ~FRmlUISystemInterface();
    void* GetInterface() const;
    void SetPlatformServices(ISurfacePlatformServices* Services);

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

class FRmlUITextInputHandler
{
public:
    FRmlUITextInputHandler();
    ~FRmlUITextInputHandler();
    void* GetHandler() const;

    bool ProcessTextEditing(const FString& Text, int32_t SelectionStart, int32_t SelectionLength);
    bool CommitText(const FString& Text);
    void CancelComposition();

private:
    struct FImpl;
    std::unique_ptr<FImpl> Impl;
};
