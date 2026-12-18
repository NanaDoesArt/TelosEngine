#pragma once

#include "RenderCoreAPI.h"
#include "Templates/SmartPointer.h"
#include "TypeRegistration.h"

#include <cstdint>

class IRHIDevice;

RENUM()
enum class ERenderGraphicsAPI : uint8_t
{
    Default,
    Vulkan,
    Direct3D11,
    Direct3D12,
    Metal,
    OpenGL,
    OpenGLES
};

struct FRenderDeviceDesc
{
    ERenderGraphicsAPI GraphicsAPI = ERenderGraphicsAPI::Default;
    uint32_t AdapterIndex = 0;
    bool bEnableDebug = false;
    bool bVSync = true;
    bool bPreferHighPerformance = true;
};

class RenderCore_API FRenderDevice
{
public:
    FRenderDevice() = default;
    ~FRenderDevice();

    FRenderDevice(const FRenderDevice&) = delete;
    FRenderDevice& operator=(const FRenderDevice&) = delete;

    bool Initialize(const FRenderDeviceDesc& Desc);
    void Shutdown();
    void WaitIdle();
    bool IsInitialized() const;
    ERenderGraphicsAPI GetGraphicsAPI() const;

private:
    friend class FTexture;
    friend class FVertexBuffer;
    friend class FIndexBuffer;
    friend class FStorageBuffer;
    friend class FShaderProgram;
    friend class FComputePass;
    friend class FRenderTargetResource;

    IRHIDevice* GetRHI() const;
    TUniquePtr<IRHIDevice> Device;
};
