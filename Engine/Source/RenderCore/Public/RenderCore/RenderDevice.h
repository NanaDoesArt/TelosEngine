#pragma once

#include "RenderCoreAPI.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"
#include "TypeRegistration.h"

#include <atomic>
#include <cstdint>
#include <type_traits>

#include "RHI/Types.h"

class FRHISubmissionThread;
class IRHIDevice;
class IRHIFence;
class FGeometryBufferPool;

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
    Bilinear,
    FXAA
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
    using FExecuteRHICommand = TDelegate<bool()>;
    using FExecuteRHICommandWithDevice = TDelegate<bool(IRHIDevice&)>;

    bool ExecuteRHICommand(FExecuteRHICommand Command);
    // Provides a provider-neutral device interface only for the duration of a
    // command on the device's serialized RHI owner thread.
    bool ExecuteRHICommand(FExecuteRHICommandWithDevice Command);

    template <typename Functor>
        requires std::is_invocable_r_v<bool, Functor&>
    bool ExecuteRHICommand(Functor&& InCommand)
    {
        FExecuteRHICommand Command;
        Command.BindLambda(eastl::forward<Functor>(InCommand));
        return ExecuteRHICommand(eastl::move(Command));
    }

    template <typename Functor>
        requires std::is_invocable_r_v<bool, Functor&, IRHIDevice&>
    bool ExecuteRHICommand(Functor&& InCommand)
    {
        FExecuteRHICommandWithDevice Command;
        Command.BindLambda(eastl::forward<Functor>(InCommand));
        return ExecuteRHICommand(eastl::move(Command));
    }

    bool IsInitialized() const;
    ERenderGraphicsAPI GetGraphicsAPI() const;
    FRHIDeviceCapabilities GetCapabilities() const;
    IRHIFence* GetGraphicsRetirementFence() const { return GraphicsRetirementFence.Get(); }
    uint64_t GetLastGraphicsRetirementValue() const
    {
        return LastGraphicsRetirementValue.load(std::memory_order_acquire);
    }
    uint64_t GetCommittedGraphicsRetirementValue() const
    {
        return LastGraphicsRetirementValue.load(std::memory_order_acquire);
    }

private:
    friend class FTexture;
    friend class FGeometryBufferPool;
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
    TSharedPtr<FGeometryBufferPool> GeometryBufferPool;
    TUniquePtr<IRHIDevice> Device;
    TUniquePtr<IRHIFence> GraphicsRetirementFence;
    std::atomic<uint64_t> LastGraphicsRetirementValue{0};
    TUniquePtr<FRHISubmissionThread> SubmissionThread;
};
