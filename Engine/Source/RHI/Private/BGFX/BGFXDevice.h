#pragma once

#include "RHI/RHIDevice.h"

// Private factory used by the RHI backend feature. No BGFX type appears here.
TUniquePtr<IRHIDevice> CreateBGFXDevice();
