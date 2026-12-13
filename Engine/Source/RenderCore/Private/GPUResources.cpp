#include "RenderCore/GPUResources.h"

bool FVertexBuffer::Create(IRHIDevice& Device, const FRHIVertexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDesc.Layout.IsValid() || InDesc.Size == 0 || !InitialData)
        return false;
    Resource = Device.CreateVertexBuffer(InDesc, InitialData);
    if (!Resource.IsValid())
        return false;
    Desc = InDesc;
    return true;
}

void FVertexBuffer::Destroy()
{
    Resource.Reset();
    Desc = FRHIVertexBufferDesc();
}

bool FVertexBuffer::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

bool FIndexBuffer::Create(IRHIDevice& Device, const FRHIIndexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (InDesc.Size == 0 || !InitialData)
        return false;
    Resource = Device.CreateIndexBuffer(InDesc, InitialData);
    if (!Resource.IsValid())
        return false;
    Desc = InDesc;
    return true;
}

void FIndexBuffer::Destroy()
{
    Resource.Reset();
    Desc = FRHIIndexBufferDesc();
}

bool FIndexBuffer::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

bool FShaderProgram::Create(IRHIDevice& Device, const FRHIShaderProgramDesc& Desc)
{
    Destroy();
    if (!Desc.IsValid())
        return false;
    Resource = Device.CreateShaderProgram(Desc);
    return Resource.IsValid() && Resource->IsValid();
}

void FShaderProgram::Destroy()
{
    Resource.Reset();
}

bool FShaderProgram::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

bool FShaderUniform::Create(IRHIDevice& Device, const FRHIUniformDesc& InDesc)
{
    Destroy();
    if (!InDesc.IsValid())
        return false;
    Resource = Device.CreateUniform(InDesc);
    if (!Resource.IsValid() || !Resource->IsValid())
        return false;
    Desc = InDesc;
    return true;
}

void FShaderUniform::Destroy()
{
    Resource.Reset();
    Desc = FRHIUniformDesc();
}

bool FShaderUniform::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}
