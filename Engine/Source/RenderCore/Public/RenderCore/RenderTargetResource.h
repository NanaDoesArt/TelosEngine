#pragma once

#include "RenderCoreAPI.h"
#include "RHI/RHIDevice.h"
#include "HAL/NativeWindowHandle.h"
#include "HAL/PixelFormat.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "RenderCore/Texture.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

class IRHIDevice;
class IRHIRenderTarget;
class IRHIPass;
class FRenderTargetResource;
class FVertexBuffer;
class FIndexBuffer;
class FShaderProgram;
class FShaderUniform;
class FVertexBuffer;
class FIndexBuffer;
class FShaderProgram;
class FShaderUniform;

// ==============================================================================
// Renderer-facing render-target description.
//
// This deliberately does not reuse RHI description types: RHI is the backend
// contract, and the renderer translates this description into backend terms at its
// own boundary.
// ==============================================================================
struct FRenderTargetResourceDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;

    EPixelFormat ColorFormat = EPixelFormat::BGRA8;
    EPixelFormat DepthFormat = EPixelFormat::D24S8;

    // Only read when bWindow is true.
    bool bWindow = false;
    bool bVSync = true;
    FNativeWindowHandle Window;
};

// ==============================================================================
// A render-target pass.
//
// Passes are the unit a renderer submits work into. Each pass binds a target and a
// target-relative pixel rectangle, so a sub-viewport can clear and draw inside its
// own rectangle without touching the rest of the target.
// ==============================================================================
class RenderCore_API FRenderPass
{
public:
    ~FRenderPass();

    FRenderPass(const FRenderPass&) = delete;
    FRenderPass& operator=(const FRenderPass&) = delete;

    void Begin(FRenderTargetResource& Target, const FIntRect& Viewport);
    void SetClearColor(const FLinearColor& Color);
    void Clear();
    void SetPipelineState(const FRHIPipelineState& State);
    void BindProgram(FShaderProgram& Program);
    void BindVertexBuffer(FVertexBuffer& Buffer);
    void BindIndexBuffer(FIndexBuffer& Buffer);
    void BindTexture(uint8_t Stage, FShaderUniform& Sampler, FTexture& Texture);
    void SetUniform(FShaderUniform& Uniform, const void* Data, uint16_t Count = 1);
    void Draw(uint32_t VertexCount, uint32_t FirstVertex = 0);
    void DrawIndexed(uint32_t IndexCount, uint32_t FirstIndex = 0);
    void End();

private:
    friend class FRenderTargetResource;

    explicit FRenderPass(TUniquePtr<IRHIPass> InPass);

    TUniquePtr<IRHIPass> Pass;
};

// ==============================================================================
// A renderer-owned render target.
//
// This is the renderer's target resource, not the game-thread-facing FRenderTarget
// in Engine. Surface windows and viewport render targets own one; higher layers see
// it only through the renderer abstractions.
// ==============================================================================
class RenderCore_API FRenderTargetResource
{
public:
    FRenderTargetResource() = default;
    ~FRenderTargetResource();

    FRenderTargetResource(const FRenderTargetResource&) = delete;
    FRenderTargetResource& operator=(const FRenderTargetResource&) = delete;

    bool Create(IRHIDevice& InDevice, const FRenderTargetResourceDesc& Desc);
    void Destroy();

    bool IsValid() const;
    bool IsWindowTarget() const { return bWindowTarget; }

    uint32_t GetWidth() const { return Width; }
    uint32_t GetHeight() const { return Height; }
    FIntPoint GetSize() const { return FIntPoint(static_cast<int32_t>(Width), static_cast<int32_t>(Height)); }
    FIntRect GetRect() const { return FIntRect(0, 0, static_cast<int32_t>(Width), static_cast<int32_t>(Height)); }
    float GetAspectRatio() const;

    bool Resize(uint32_t Width, uint32_t Height);

    // Creates a pass over this target. Callers own the returned pass; the primary
    // pass below is owned by the target itself for its background clear.
    TUniquePtr<FRenderPass> CreatePass(const char* DebugName);
    FRenderPass* GetPrimaryPass() const { return PrimaryPass.Get(); }

    void SetClearColor(const FLinearColor& InColor) { ClearColor = InColor; }
    const FLinearColor& GetClearColor() const { return ClearColor; }

    // Renderer-level view of the target's color plane. Render-target subclasses in
    // Engine expose this through their texture accessors; game code never sees it.
    FTexture* GetColorTexture() { return ColorTexture.IsValid() ? &ColorTexture : nullptr; }
    const FTexture* GetColorTexture() const { return ColorTexture.IsValid() ? &ColorTexture : nullptr; }

    void Clear();

    IRHIDevice* GetDevice() const { return Device; }

private:
    friend class FRenderPass;

    IRHIRenderTarget* GetRHITarget() const { return Target.Get(); }

    IRHIDevice* Device = nullptr;
    TUniquePtr<IRHIRenderTarget> Target;
    TUniquePtr<FRenderPass> PrimaryPass;
    FTexture ColorTexture;
    FLinearColor ClearColor{ 0.055f, 0.065f, 0.085f, 1.0f };
    uint32_t Width = 0;
    uint32_t Height = 0;
    bool bWindowTarget = false;
};
