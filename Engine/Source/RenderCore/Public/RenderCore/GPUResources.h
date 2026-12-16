#pragma once

#include "RenderCoreAPI.h"
#include "RHI/RHIDevice.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Templates/SmartPointer.h"

class FRenderPass;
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

class RenderCore_API FShaderUniform
{
public:
    bool Create(IRHIDevice& Device, const FRHIUniformDesc& Desc);
    void Destroy();
    bool IsValid() const;
    const FRHIUniformDesc& GetDesc() const { return Desc; }

private:
    friend class FRenderPass;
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
    void Destroy();
    bool IsValid() const;

    const TArray<FShaderProgramParameter>& GetParameters() const { return Parameters; }
    const FShaderProgramParameter* FindParameter(const char* Name) const;
    const FShaderProgramParameter* FindParameter(ERHIShaderStage Stage, const char* Name) const;

    // Resolve the runtime RHI binding created from reflected metadata. Texture
    // lookup accepts either the texture declaration or its paired sampler name.
    FShaderUniform* FindUniformBinding(const char* Name);
    FShaderUniform* FindTextureBinding(const char* Name);
    bool SetUniform(FRenderPass& Pass, const char* Name, const void* Data, uint16_t Count = 1);
    bool BindTexture(FRenderPass& Pass, const char* Name, FTexture& Texture);

private:
    friend class FRenderPass;
    struct FBinding
    {
        FString Name;
        FShaderUniform Uniform;
    };

    TArray<FBinding> Bindings;
    TArray<FShaderProgramParameter> Parameters;
    TUniquePtr<IRHIShaderProgram> Resource;
};
