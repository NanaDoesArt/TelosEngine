#pragma once

#include "RHIAPI.h"
#include "RHI/Types.h"
#include "RHI/Primitives.h"
#include "Templates/SmartPointer.h"

// Provider-neutral explicit rendering device. Resource creation, recording,
// submission, and presentation are separate operations; no immediate-mode pass
// or backend-specific object is part of this contract.
class RHI_API IRHIDevice
{
public:
    virtual ~IRHIDevice() = default;

    IRHIDevice(const IRHIDevice&) = delete;
    IRHIDevice& operator=(const IRHIDevice&) = delete;

    virtual bool Initialize(const FRHIDeviceDesc& Desc) = 0;
    virtual void Shutdown() = 0;
    virtual bool IsInitialized() const = 0;

    virtual const char* GetBackendName() const = 0;
    virtual ERHIGraphicsAPI GetGraphicsAPI() const = 0;
    virtual FRHIAdapterInfo GetAdapterInfo() const = 0;

    // Backends opt in only when queue submission and presentation may be owned by
    // a dedicated host thread. Context-bound backends keep these operations on the
    // Render Thread by default.
    virtual bool SupportsDedicatedQueueSubmissionThread() const { return false; }

    virtual FRHIDeviceCapabilities GetCapabilities() const = 0;
    virtual FRHIFormatCapabilities GetFormatCapabilities(ERHIFormat Format) const = 0;

    virtual TUniquePtr<IRHIBuffer> CreateBuffer(
        const FRHIBufferCreateDesc& Desc,
        const void* InitialData = nullptr) = 0;
    virtual TUniquePtr<IRHITexture> CreateTexture(const FRHITextureDesc& Desc) = 0;
    virtual TUniquePtr<IRHITextureView> CreateTextureView(const FRHITextureViewDesc& Desc) = 0;
    virtual TUniquePtr<IRHISampler> CreateSampler(const FRHISamplerDesc& Desc) = 0;

    virtual TUniquePtr<IRHIShaderModule> CreateShaderModule(const FRHIShaderModuleDesc& Desc) = 0;
    virtual TUniquePtr<IRHIResourceLayout> CreateResourceLayout(const FRHIResourceLayoutDesc& Desc) = 0;
    virtual TUniquePtr<IRHIBindingSet> CreateBindingSet(const FRHIBindingSetDesc& Desc) = 0;
    virtual TUniquePtr<IRHIGraphicsPipeline> CreateGraphicsPipeline(const FRHIGraphicsPipelineDesc& Desc) = 0;
    virtual TUniquePtr<IRHIComputePipeline> CreateComputePipeline(const FRHIComputePipelineDesc& Desc) = 0;

    virtual TUniquePtr<IRHIFramebuffer> CreateFramebuffer(const FRHIFramebufferDesc& Desc) = 0;
    virtual TUniquePtr<IRHISurface> CreateSurface(const FRHISurfaceDesc& Desc) = 0;
    virtual TUniquePtr<IRHISwapChain> CreateSwapChain(const FRHISwapChainDesc& Desc) = 0;

    virtual TUniquePtr<IRHICommandAllocator> CreateCommandAllocator(ERHICommandQueueType Type) = 0;
    virtual TUniquePtr<IRHICommandList> CreateCommandList(
        ERHICommandQueueType Type,
        IRHICommandAllocator& Allocator) = 0;
    virtual IRHICommandQueue* GetCommandQueue(ERHICommandQueueType Type) = 0;
    virtual TUniquePtr<IRHIFence> CreateFence(uint64_t InitialValue = 0) = 0;

    virtual void WaitIdle() = 0;

protected:
    IRHIDevice() = default;
};

// Selects the highest-priority registered backend that explicitly supports the
// requested API. Default uses backend priority; explicit requests never silently
// fall back to a different graphics API.
RHI_API TUniquePtr<IRHIDevice> CreateRHIDevice(const FRHIDeviceDesc& Desc);
