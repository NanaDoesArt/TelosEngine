#pragma once

#include "RenderCoreAPI.h"
#include "Templates/SmartPointer.h"
#include "TypeRegistration.h"

#include <cstdint>
#include <functional>

#include "RHI/Types.h"

class FRHISubmissionThread;
class IRHIDevice;
class IRHIFence;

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

RENUM()
enum class ERenderUpscalingFilter : uint8_t
{
    Nearest,
    Bilinear
};

struct FRenderDeviceDesc
{
    ERenderGraphicsAPI GraphicsAPI = ERenderGraphicsAPI::Default;
    uint32_t AdapterIndex = 0;
    bool bEnableDebug = false;
    bool bVSync = false;
    bool bPreferHighPerformance = true;
};

class RenderCore_API FRenderDevice
{
public:
    FRenderDevice();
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
    // Provides a provider-neutral device interface only for the duration of a
    // command on the device's serialized RHI owner thread.
    bool ExecuteRHICommand(std::function<bool(IRHIDevice&)> Command);

    bool IsInitialized() const;
    ERenderGraphicsAPI GetGraphicsAPI() const;
    FRHIDeviceCapabilities GetCapabilities() const;
    IRHIFence* GetGraphicsRetirementFence() const { return GraphicsRetirementFence.Get(); }
    uint64_t GetLastGraphicsRetirementValue() const { return LastGraphicsRetirementValue; }

private:
    friend class FTexture;
    friend class FVertexBuffer;
    friend class FIndexBuffer;
    friend class FStorageBuffer;
    friend class FShaderProgram;
    friend class FComputePass;
    friend class FRenderTargetResource;
    friend class FRenderPass;

    uint64_t GetNextGraphicsRetirementValue() const;
    void CommitGraphicsRetirementValue(uint64_t Value);
    IRHIDevice* GetRHI() const;
    TUniquePtr<IRHIDevice> Device;
    TUniquePtr<IRHIFence> GraphicsRetirementFence;
    uint64_t LastGraphicsRetirementValue = 0;
    TUniquePtr<FRHISubmissionThread> SubmissionThread;
};
