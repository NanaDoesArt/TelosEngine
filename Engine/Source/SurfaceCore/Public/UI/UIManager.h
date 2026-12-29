#pragma once

#include "SurfaceCoreAPI.h"
#include "UI/UIContext.h"
#include "Templates/SmartPointer.h"

class FRenderDevice;
class IShaderProgramFactory;
class IUIResourceProvider;
class FUIManagerImpl;

// Owns the process-wide RmlUi runtime and all its contexts. RmlUi types are
// deliberately hidden from public engine headers.
class SurfaceCore_API FUIManager
{
public:
    FUIManager();
    ~FUIManager();

    FUIManager(const FUIManager&) = delete;
    FUIManager& operator=(const FUIManager&) = delete;
    FUIManager(FUIManager&&) = delete;
    FUIManager& operator=(FUIManager&&) = delete;

    bool Initialize(FRenderDevice& Device, IShaderProgramFactory& ShaderPrograms);
    void Shutdown();
    bool IsInitialized() const;

    IUIContext* CreateContext(const FUIContextDesc& Desc);
    bool DestroyContext(IUIContext& Context);

    // The provider is borrowed and must outlive the manager or be cleared before
    // it is destroyed. It can resolve project/package paths and decode images.
    void SetResourceProvider(IUIResourceProvider* Provider);

    bool LoadFontFace(const FString& Path, bool bFallback = false);

private:
    TUniquePtr<FUIManagerImpl> Impl;
};
