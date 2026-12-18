#pragma once

#include "RHIAPI.h"
#include "RHI/Types.h"
#include "RHI/Primitives.h"
#include "Templates/SmartPointer.h"

// ==============================================================================
// RHI device, resource, and transitional immediate-pass interfaces.
//
// The explicit command-list model is declared in RHI/Primitives.h. The immediate
// pass interfaces below remain temporarily so RenderCore can migrate in stages.
// Backend scheduling identifiers and native command objects never appear here.
// ==============================================================================

class RHI_API IRHITexture : public IRHIResource
{
public:
    virtual ~IRHITexture() = default;

    IRHITexture(const IRHITexture&) = delete;
    IRHITexture& operator=(const IRHITexture&) = delete;

    virtual const FRHITextureDesc& GetDesc() const = 0;
    virtual bool IsValid() const override = 0;
    virtual bool Update(uint8_t Mip, uint16_t X, uint16_t Y, uint16_t Width, uint16_t Height, const void* Data, uint32_t DataSize) = 0;

protected:
    IRHITexture() = default;
};

class RHI_API IRHIRenderTarget : public IRHIResource
{
public:
    virtual ~IRHIRenderTarget() = default;

    IRHIRenderTarget(const IRHIRenderTarget&) = delete;
    IRHIRenderTarget& operator=(const IRHIRenderTarget&) = delete;

    virtual const FRHIRenderTargetDesc& GetDesc() const = 0;
    virtual bool IsWindowTarget() const = 0;
    virtual bool IsValid() const override = 0;
    virtual bool Resize(uint32_t Width, uint32_t Height) = 0;

    // Target-owned texture views. They remain valid only while the target is alive and
    // are null when the backend cannot expose the attachment (for example, a device-
    // owned main swap chain).
    virtual IRHITexture* GetColorTexture() = 0;
    virtual IRHITexture* GetDepthTexture() = 0;

    uint32_t GetWidth() const { return GetDesc().Width; }
    uint32_t GetHeight() const { return GetDesc().Height; }

protected:
    IRHIRenderTarget() = default;
};


class RHI_API IRHIVertexBuffer : public IRHIResource
{
public:
    virtual ~IRHIVertexBuffer() = default;
    virtual const FRHIVertexBufferDesc& GetDesc() const = 0;
    virtual bool IsValid() const override = 0;
protected:
    IRHIVertexBuffer() = default;
};

class RHI_API IRHIIndexBuffer : public IRHIResource
{
public:
    virtual ~IRHIIndexBuffer() = default;
    virtual const FRHIIndexBufferDesc& GetDesc() const = 0;
    virtual bool IsValid() const override = 0;
protected:
    IRHIIndexBuffer() = default;
};

class RHI_API IRHIStorageBuffer : public IRHIResource
{
public:
    virtual ~IRHIStorageBuffer() = default;
    virtual const FRHIStorageBufferDesc& GetDesc() const = 0;
    virtual bool IsValid() const override = 0;
    virtual bool Update(uint32_t Offset, const void* Data, uint32_t Size) = 0;
    // Explicit blocking readback for diagnostics and validation. This may stall the GPU
    // and should not be used in a per-frame rendering path.
    virtual bool Readback(uint32_t Offset, void* Data, uint32_t Size) = 0;
protected:
    IRHIStorageBuffer() = default;
};

class RHI_API IRHIShaderProgram : public IRHIResource
{
public:
    virtual ~IRHIShaderProgram() = default;
    virtual bool IsValid() const override = 0;
protected:
    IRHIShaderProgram() = default;
};


class RHI_API IRHIComputeShaderProgram : public IRHIResource
{
public:
    virtual ~IRHIComputeShaderProgram() = default;
    virtual bool IsValid() const override = 0;
protected:
    IRHIComputeShaderProgram() = default;
};


class IRHIUniform;

class RHI_API IRHIComputePass
{
public:
    virtual ~IRHIComputePass() = default;

    virtual bool Begin() = 0;
    virtual bool BindProgram(IRHIComputeShaderProgram& Program) = 0;
    virtual bool BindStorageBuffer(uint8_t Binding, IRHIStorageBuffer& Buffer, ERHIAccess Access) = 0;
    // Optional compute resource bindings. Backends that cannot bind compute
    // textures or uniforms may leave these unsupported.
    virtual bool BindStorageTexture(uint8_t Binding, IRHITexture& Texture, ERHIAccess Access)
    {
        (void)Binding; (void)Texture; (void)Access;
        return false;
    }
    virtual bool SetUniform(IRHIUniform& Uniform, const void* Data, uint16_t Count = 1)
    {
        (void)Uniform; (void)Data; (void)Count;
        return false;
    }
    virtual bool BindTexture(uint8_t Stage, IRHIUniform& Sampler, IRHITexture& Texture)
    {
        (void)Stage; (void)Sampler; (void)Texture;
        return false;
    }
    virtual bool Dispatch(uint32_t GroupCountX, uint32_t GroupCountY = 1, uint32_t GroupCountZ = 1) = 0;
    virtual void End() = 0;

protected:
    IRHIComputePass() = default;
};


class RHI_API IRHIUniform : public IRHIResource
{
public:
    virtual ~IRHIUniform() = default;
    virtual const FRHIUniformDesc& GetDesc() const = 0;
    virtual bool IsValid() const override = 0;
protected:
    IRHIUniform() = default;
};

class RHI_API IRHIPass
{
public:
    virtual ~IRHIPass() = default;

    IRHIPass(const IRHIPass&) = delete;
    IRHIPass& operator=(const IRHIPass&) = delete;

    // Binds the pass to a target and the target-relative pixel rectangle it may write.
    virtual void Begin(IRHIRenderTarget& Target, const FRHIRect& Viewport) = 0;

    virtual void SetClearColor(const FRHIColor& Color) = 0;
    virtual void Clear() = 0;

    virtual void SetPipelineState(const FRHIPipelineState& State) = 0;
    virtual void BindProgram(IRHIShaderProgram& Program) = 0;
    virtual void BindVertexBuffer(IRHIVertexBuffer& Buffer) = 0;
    virtual void BindIndexBuffer(IRHIIndexBuffer& Buffer) = 0;
    virtual void BindTexture(uint8_t Stage, IRHIUniform& Sampler, IRHITexture& Texture) = 0;
    virtual void SetUniform(IRHIUniform& Uniform, const void* Data, uint16_t Count = 1) = 0;
    virtual void Draw(uint32_t VertexCount, uint32_t FirstVertex = 0) = 0;
    virtual void DrawIndexed(uint32_t IndexCount, uint32_t FirstIndex = 0) = 0;

    // Declares that the pass must be processed even when it has no draw calls.
    // Renderers call this after submitting their work.
    virtual void End() = 0;

protected:
    IRHIPass() = default;
};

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
    virtual ERHIGraphicsAPI GetGraphicsAPI() const { return ERHIGraphicsAPI::Default; }
    virtual FRHIDeviceCapabilities GetCapabilities() const = 0;
    virtual FRHIFormatCapabilities GetFormatCapabilities(ERHIFormat Format) const
    {
        (void)Format;
        return FRHIFormatCapabilities();
    }
    virtual FRHIShaderCompilerOptions GetShaderCompilerOptions() const = 0;

    virtual TUniquePtr<IRHIRenderTarget> CreateRenderTarget(const FRHIRenderTargetDesc& Desc) = 0;
    virtual TUniquePtr<IRHITexture> CreateTexture(const FRHITextureDesc& Desc) = 0;
    virtual TUniquePtr<IRHIVertexBuffer> CreateVertexBuffer(const FRHIVertexBufferDesc& Desc, const void* InitialData) = 0;
    virtual TUniquePtr<IRHIIndexBuffer> CreateIndexBuffer(const FRHIIndexBufferDesc& Desc, const void* InitialData) = 0;
    virtual TUniquePtr<IRHIStorageBuffer> CreateStorageBuffer(const FRHIStorageBufferDesc& Desc, const void* InitialData) = 0;
    // Compiles an intermediate shader representation using the active backend's
    // toolchain and target. The returned bytes are opaque to RHI clients.
    virtual bool CompileShader(const FRHIShaderCompileDesc& Desc, TArray<uint8_t>& OutBinary) = 0;
    virtual TUniquePtr<IRHIShaderProgram> CreateShaderProgram(const FRHIShaderProgramDesc& Desc) = 0;
    virtual TUniquePtr<IRHIComputeShaderProgram> CreateComputeShaderProgram(const FRHIComputeShaderProgramDesc& Desc) = 0;
    virtual TUniquePtr<IRHIComputePass> CreateComputePass(const char* DebugName) = 0;
    virtual TUniquePtr<IRHIUniform> CreateUniform(const FRHIUniformDesc& Desc) = 0;
    virtual TUniquePtr<IRHIPass> CreatePass(const char* DebugName) = 0;

    // Explicit RHI primitives. Transitional backends may leave these unavailable
    // while the engine migrates from the legacy immediate-mode pass API.
    virtual TUniquePtr<IRHIBuffer> CreateBuffer(const FRHIBufferCreateDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHIBuffer>();
    }
    virtual TUniquePtr<IRHITextureView> CreateTextureView(const FRHITextureViewDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHITextureView>();
    }
    virtual TUniquePtr<IRHISampler> CreateSampler(const FRHISamplerDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHISampler>();
    }
    virtual TUniquePtr<IRHIShaderModule> CreateShaderModule(const FRHIShaderModuleDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHIShaderModule>();
    }
    virtual TUniquePtr<IRHIResourceLayout> CreateResourceLayout(const FRHIResourceLayoutDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHIResourceLayout>();
    }
    virtual TUniquePtr<IRHIBindingSet> CreateBindingSet(const FRHIBindingSetDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHIBindingSet>();
    }
    virtual TUniquePtr<IRHIGraphicsPipeline> CreateGraphicsPipeline(const FRHIGraphicsPipelineDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHIGraphicsPipeline>();
    }
    virtual TUniquePtr<IRHIComputePipeline> CreateComputePipeline(const FRHIComputePipelineDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHIComputePipeline>();
    }
    virtual TUniquePtr<IRHIFramebuffer> CreateFramebuffer(const FRHIFramebufferDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHIFramebuffer>();
    }
    virtual TUniquePtr<IRHISurface> CreateSurface(const FRHISurfaceDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHISurface>();
    }
    virtual TUniquePtr<IRHISwapChain> CreateSwapChain(const FRHISwapChainDesc& Desc)
    {
        (void)Desc;
        return TUniquePtr<IRHISwapChain>();
    }
    virtual TUniquePtr<IRHICommandAllocator> CreateCommandAllocator(ERHICommandQueueType Type)
    {
        (void)Type;
        return TUniquePtr<IRHICommandAllocator>();
    }
    virtual TUniquePtr<IRHICommandList> CreateCommandList(
        ERHICommandQueueType Type, IRHICommandAllocator& Allocator)
    {
        (void)Type; (void)Allocator;
        return TUniquePtr<IRHICommandList>();
    }
    virtual TUniquePtr<IRHIFence> CreateFence(uint64_t InitialValue = 0)
    {
        (void)InitialValue;
        return TUniquePtr<IRHIFence>();
    }
    virtual IRHICommandQueue* GetCommandQueue(ERHICommandQueueType Type)
    {
        (void)Type;
        return nullptr;
    }

    virtual void BeginFrame() = 0;
    virtual void EndFrame() = 0;
    virtual void WaitIdle() = 0;

protected:
    IRHIDevice() = default;
};

// Selects the highest-priority registered backend that explicitly supports the
// requested API. Default uses backend priority; explicit requests never silently
// fall back to a different graphics API.
RHI_API TUniquePtr<IRHIDevice> CreateRHIDevice(
    ERHIGraphicsAPI RequestedAPI = ERHIGraphicsAPI::Default);
