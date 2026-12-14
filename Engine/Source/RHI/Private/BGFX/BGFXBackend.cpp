#include "BGFX/BGFXBackend.h"

#include "BGFX/BGFXDevice.h"

TUniquePtr<IRHIDevice> FBGFXBackend::CreateDevice()
{
    return CreateBGFXDevice();
}
