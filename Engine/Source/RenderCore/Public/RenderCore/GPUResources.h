#pragma once

#include "RenderCoreAPI.h"
#include "RHI/RHIDevice.h"
#include "Templates/SmartPointer.h"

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
    bool Create(IRHIDevice& Device, const FRHIIndexBufferDesc& Desc, const void* InitialData);
    void Destroy();
    bool IsValid() const;
    const FRHIIndexBufferDesc& GetDesc() const { return Desc; }

private:
    friend class FRenderPass;
    FRHIIndexBufferDesc Desc;
    TUniquePtr<IRHIIndexBuffer> Resource;
};

class RenderCore_API FShaderProgram
{
public:
    bool Create(IRHIDevice& Device, const FRHIShaderProgramDesc& Desc);
    void Destroy();
    bool IsValid() const;

private:
    friend class FRenderPass;
    TUniquePtr<IRHIShaderProgram> Resource;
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
    FRHIUniformDesc Desc;
    TUniquePtr<IRHIUniform> Resource;
};
