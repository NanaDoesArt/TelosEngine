#pragma once

#include "RenderCoreAPI.h"
#include "RHI/RHIDevice.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Templates/SmartPointer.h"

class FRenderPass;
class FComputePass;
class FTexture;

// Renderer-facing reflected shader parameter metadata. This mirrors the
// backend-neutral reflection data in RHI while keeping backend handles hidden.
using FShaderProgramParameter = FRHIShaderParameter;

// RenderCore-owned GPU resources. These wrappers deliberately expose no backend
// handles; their RHI objects are consumed only by FRenderPass.
class RenderCore_API FVertexBuffer
{
public:
    bool Create(IRHIDevice& Device, const FRHIVertexBufferDesc& Desc, const void* InitialData);
    void Destroy();
    bool IsValid() const;
    const FRHIVertexBufferDesc& GetDesc() const { return Desc; }

private:
    friend class FRenderPass;
    FRHIVertexBufferDesc Desc;
    TUniquePtr<IRHIVertexBuffer> Resource;
};

class RenderCore_API FIndexBuffer
{
public:
    bool Create(IRHIDevice& Device, const FRHIIndexBufferDesc& InDesc, const void* InitialData);
    void Destroy();
    bool IsValid() const;
    const FRHIIndexBufferDesc& GetDesc() const { return Desc; }

private:
    friend class FRenderPass;
    FRHIIndexBufferDesc Desc;
    TUniquePtr<IRHIIndexBuffer> Resource;
};

class RenderCore_API FStorageBuffer
{
public:
    bool Create(IRHIDevice& Device, const FRHIStorageBufferDesc& InDesc, const void* InitialData = nullptr);
    void Destroy();
    bool IsValid() const;
    const FRHIStorageBufferDesc& GetDesc() const { return Desc; }
    bool Update(uint32_t Offset, const void* Data, uint32_t Size);
    bool Readback(uint32_t Offset, void* Data, uint32_t Size);

private:
    friend class FComputePass;
    friend class FRenderPass;
    FRHIStorageBufferDesc Desc;
    TUniquePtr<IRHIStorageBuffer> Resource;
};

class RenderCore_API FShaderUniform
{
public:
    bool Create(IRHIDevice& Device, const FRHIUniformDesc& Desc);
    void Destroy();
    bool IsValid() const;
    const FRHIUniformDesc& GetDesc() const { return Desc; }

private:
    friend class FRenderPass;
    friend class FComputePass;
    friend class FShaderProgram;
    FRHIUniformDesc Desc;
    TUniquePtr<IRHIUniform> Resource;
};

class RenderCore_API FShaderProgram
{
public:
    bool Create(
        IRHIDevice& Device,
        const FRHIShaderProgramDesc& Desc,
        const TArray<FRHIShaderParameter>& Parameters = TArray<FRHIShaderParameter>());
    bool Create(
        IRHIDevice& Device,
        const FRHIComputeShaderProgramDesc& Desc,
        const TArray<FRHIShaderParameter>& Parameters = TArray<FRHIShaderParameter>());
    void Destroy();
    bool IsValid() const;
    bool IsCompute() const { return bCompute; }
    const uint32_t* GetThreadGroupSize() const { return ThreadGroupSize; }

    const TArray<FShaderProgramParameter>& GetParameters() const { return Parameters; }
    const FShaderProgramParameter* FindParameter(const char* Name) const;
    const FShaderProgramParameter* FindParameter(ERHIShaderStage Stage, const char* Name) const;

    // Resolve the runtime RHI binding created from reflected metadata. Texture
    // lookup accepts either the texture declaration or its paired sampler name.
    FShaderUniform* FindUniformBinding(const char* Name);
    FShaderUniform* FindTextureBinding(const char* Name);
    bool SetUniform(FRenderPass& Pass, const char* Name, const void* Data, uint16_t Count = 1);
    bool BindTexture(FRenderPass& Pass, const char* Name, FTexture& Texture);
    bool SetUniform(FComputePass& Pass, const char* Name, const void* Data, uint16_t Count = 1);
    bool BindTexture(FComputePass& Pass, const char* Name, FTexture& Texture);
    bool BindStorageBuffer(
        FComputePass& Pass,
        const char* Name,
        FStorageBuffer& Buffer,
        ERHIAccess Access = ERHIAccess::ReadWrite);

private:
    friend class FRenderPass;
    friend class FComputePass;
    struct FBinding
    {
        FString Name;
        FShaderUniform Uniform;
    };

    bool CreateBindings(IRHIDevice& Device, const TArray<FRHIShaderParameter>& InParameters);
    bool SetUniformBinding(
        class FRenderPass* GraphicsPass,
        class FComputePass* ComputePass,
        const char* Name,
        const void* Data,
        uint16_t Count);
    bool BindTextureBinding(
        class FRenderPass* GraphicsPass,
        class FComputePass* ComputePass,
        const char* Name,
        FTexture& Texture);

    TArray<FBinding> Bindings;
    TArray<FShaderProgramParameter> Parameters;
    TUniquePtr<IRHIShaderProgram> Resource;
    TUniquePtr<IRHIComputeShaderProgram> ComputeResource;
    uint32_t ThreadGroupSize[3] = { 1, 1, 1 };
    bool bCompute = false;
};

// Renderer-facing compute pass wrapper. It consumes storage buffers and compute
// programs without exposing a backend compute pass or backend handles.
class RenderCore_API FComputePass
{
public:
    FComputePass() = default;
    ~FComputePass();

    FComputePass(const FComputePass&) = delete;
    FComputePass& operator=(const FComputePass&) = delete;

    bool Create(IRHIDevice& Device, const char* DebugName = nullptr);
    void Destroy();
    bool IsValid() const;

    bool Begin();
    bool BindProgram(FShaderProgram& Program);
    bool BindStorageBuffer(
        uint8_t Binding,
        FStorageBuffer& Buffer,
        ERHIAccess Access = ERHIAccess::ReadWrite);
    bool BindStorageTexture(
        uint8_t Binding,
        FTexture& Texture,
        ERHIAccess Access = ERHIAccess::ReadWrite);
    bool SetUniform(FShaderUniform& Uniform, const void* Data, uint16_t Count = 1);
    bool BindTexture(uint8_t Stage, FShaderUniform& Sampler, FTexture& Texture);
    bool Dispatch(uint32_t GroupCountX, uint32_t GroupCountY = 1, uint32_t GroupCountZ = 1);
    void End();

private:
    friend class FShaderProgram;
    IRHIDevice* Device = nullptr;
    TUniquePtr<IRHIComputePass> Resource;
};

// Renderer-facing texture helpers are defined in Texture.h; FTexture is only
// forward-declared here to keep this header focused on GPU resource bindings.
