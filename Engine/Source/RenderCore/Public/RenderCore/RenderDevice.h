#pragma once

#include "RenderCoreAPI.h"
#include "Templates/SmartPointer.h"
#include "TypeRegistration.h"

#include <cstdint>
#include <functional>

class IRHIDevice;
class FRHISubmissionThread;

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

    // Executes one backend queue operation on the device's submission owner.
    // Backends that do not opt into a dedicated RHI thread execute inline on the
    // calling Render Thread, preserving context/thread-affinity constraints.
    bool ExecuteRHICommand(std::function<bool()> Command);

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
    TUniquePtr<FRHISubmissionThread> SubmissionThread;
};
