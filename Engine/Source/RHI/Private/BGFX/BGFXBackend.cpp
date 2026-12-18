#include "BGFX/BGFXBackend.h"

#include "BGFX/BGFXDevice.h"

bool FBGFXBackend::SupportsAPI(ERHIGraphicsAPI API) const
{
    if (API == ERHIGraphicsAPI::Default)
    {
        return true;
    }

    switch (API)
    {
    case ERHIGraphicsAPI::Vulkan:
    #if defined(_WIN32) || defined(__linux__) || defined(__ANDROID__)
        return true;
    #else
        return false;
    #endif

    case ERHIGraphicsAPI::Direct3D11:
    case ERHIGraphicsAPI::Direct3D12:
    #if defined(_WIN32)
        return true;
    #else
        return false;
    #endif

    case ERHIGraphicsAPI::Metal:
    #if defined(__APPLE__)
        return true;
    #else
        return false;
    #endif

    case ERHIGraphicsAPI::OpenGL:
        return true;

    case ERHIGraphicsAPI::OpenGLES:
    #if defined(__ANDROID__)
        return true;
    #else
        return false;
    #endif

    case ERHIGraphicsAPI::Default:
    default:
        return false;
    }
}

TUniquePtr<IRHIDevice> FBGFXBackend::CreateDevice()
{
    return CreateBGFXDevice();
}
