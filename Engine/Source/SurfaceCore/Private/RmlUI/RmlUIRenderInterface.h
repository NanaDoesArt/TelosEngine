#pragma once

#include "Rendering/SurfaceDrawList.h"

#include <memory>

class ISurfaceResourceProvider;

// Opaque bridge to RmlUi's RenderInterface. RmlUi headers are intentionally
// confined to the corresponding .cpp implementation.
class FRmlUIRenderInterface
{
public:
    FRmlUIRenderInterface();
    ~FRmlUIRenderInterface();

    FRmlUIRenderInterface(const FRmlUIRenderInterface&) = delete;
    FRmlUIRenderInterface& operator=(const FRmlUIRenderInterface&) = delete;

    void* GetInterface() const;
    void SetResourceProvider(ISurfaceResourceProvider* Provider);
    bool BeginDrawList(FSurfaceDrawList& DrawList);
    void EndDrawList();
    void CollectReleasedResources(FSurfaceDrawList& DrawList);

private:
    struct FImpl;
    std::unique_ptr<FImpl> Impl;
};
