#include "RenderCore/RenderDevice.h"

#include "RHI/RHIDevice.h"

namespace
{
    ERHIGraphicsAPI ToRHIGraphicsAPI(ERenderGraphicsAPI API)
    {
        switch (API)
        {
        case ERenderGraphicsAPI::Vulkan: return ERHIGraphicsAPI::Vulkan;
        case ERenderGraphicsAPI::Direct3D11: return ERHIGraphicsAPI::Direct3D11;
        case ERenderGraphicsAPI::Direct3D12: return ERHIGraphicsAPI::Direct3D12;
        case ERenderGraphicsAPI::Metal: return ERHIGraphicsAPI::Metal;
        case ERenderGraphicsAPI::OpenGL: return ERHIGraphicsAPI::OpenGL;
        case ERenderGraphicsAPI::OpenGLES: return ERHIGraphicsAPI::OpenGLES;
        case ERenderGraphicsAPI::Default:
        default: return ERHIGraphicsAPI::Default;
        }
    }

    ERenderGraphicsAPI FromRHIGraphicsAPI(ERHIGraphicsAPI API)
    {
        switch (API)
        {
        case ERHIGraphicsAPI::Vulkan: return ERenderGraphicsAPI::Vulkan;
        case ERHIGraphicsAPI::Direct3D11: return ERenderGraphicsAPI::Direct3D11;
        case ERHIGraphicsAPI::Direct3D12: return ERenderGraphicsAPI::Direct3D12;
        case ERHIGraphicsAPI::Metal: return ERenderGraphicsAPI::Metal;
        case ERHIGraphicsAPI::OpenGL: return ERenderGraphicsAPI::OpenGL;
        case ERHIGraphicsAPI::OpenGLES: return ERenderGraphicsAPI::OpenGLES;
        case ERHIGraphicsAPI::Default:
        default: return ERenderGraphicsAPI::Default;
        }
    }
}

FRenderDevice::~FRenderDevice()
{
    Shutdown();
}

bool FRenderDevice::Initialize(const FRenderDeviceDesc& Desc)
{
    Shutdown();
    FRHIDeviceDesc RHIDesc;
    RHIDesc.GraphicsAPI = ToRHIGraphicsAPI(Desc.GraphicsAPI);
    RHIDesc.AdapterIndex = Desc.AdapterIndex;
    RHIDesc.bEnableDebug = Desc.bEnableDebug;
    RHIDesc.bVSync = Desc.bVSync;
    RHIDesc.bPreferHighPerformance = Desc.bPreferHighPerformance;
    Device = CreateRHIDevice(RHIDesc);
    return IsInitialized();
}

void FRenderDevice::Shutdown()
{
    if (!Device.IsValid())
        return;
    if (Device->IsInitialized())
    {
        Device->WaitIdle();
        Device->Shutdown();
    }
    Device.Reset();
}

void FRenderDevice::WaitIdle()
{
    if (Device.IsValid() && Device->IsInitialized())
        Device->WaitIdle();
}

bool FRenderDevice::IsInitialized() const
{
    return Device.IsValid() && Device->IsInitialized();
}

ERenderGraphicsAPI FRenderDevice::GetGraphicsAPI() const
{
    return IsInitialized() ? FromRHIGraphicsAPI(Device->GetGraphicsAPI())
        : ERenderGraphicsAPI::Default;
}

IRHIDevice* FRenderDevice::GetRHI() const
{
    return Device.Get();
}
