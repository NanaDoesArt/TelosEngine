#pragma once

#include "SurfaceAPI.h"
#include "HAL/NativeWindowHandle.h"
#include "HAL/PixelFormat.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "RenderCore/RenderTargetResource.h"

#include <cstdint>

class FRenderDevice;

// ==============================================================================
// Surface-level description of a render target it owns.
//
// Surface is the layer that opens windows and presents their swap chains. The
// description stays in Surface/RenderCore terms; the RHI description is built
// inside the implementation.
// ==============================================================================
struct FSurfaceRenderTargetDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;

    EPixelFormat ColorFormat = EPixelFormat::BGRA8;
    EPixelFormat DepthFormat = EPixelFormat::D24S8;

    bool bWindow = false;
    bool bVSync = false;
    FNativeWindowHandle Window;
};

// ==============================================================================
// A render target owned by a Surface window or Surface viewport host.
//
// It wraps the renderer-owned target resource and adds the clear color Surface uses
// to paint the window background before layers run.
// ==============================================================================
class Surface_API FSurfaceRenderTarget
{
public:
    FSurfaceRenderTarget() = default;
    ~FSurfaceRenderTarget();

    FSurfaceRenderTarget(const FSurfaceRenderTarget&) = delete;
    FSurfaceRenderTarget& operator=(const FSurfaceRenderTarget&) = delete;

    bool Create(FRenderDevice& InDevice, const FSurfaceRenderTargetDesc& Desc);
    void Destroy();

    bool IsValid() const { return Resource.IsValid(); }
    bool IsWindowTarget() const { return Resource.IsWindowTarget(); }

    uint32_t GetWidth() const { return Resource.GetWidth(); }
    uint32_t GetHeight() const { return Resource.GetHeight(); }
    FIntPoint GetSize() const { return Resource.GetSize(); }

    bool Resize(uint32_t Width, uint32_t Height) { return Resource.Resize(Width, Height); }

    FRenderTargetResource& GetResource() { return Resource; }
    const FRenderTargetResource& GetResource() const { return Resource; }

    void SetClearColor(const FLinearColor& InColor) { ClearColor = InColor; }
    const FLinearColor& GetClearColor() const { return ClearColor; }

    TUniquePtr<FRenderPass> CreatePass(const char* DebugName) { return Resource.CreatePass(DebugName); }
    FRenderPass* GetPrimaryPass() const { return Resource.GetPrimaryPass(); }

private:
    FRenderTargetResource Resource;
    FLinearColor ClearColor{ 0.055f, 0.065f, 0.085f, 1.0f };
};
