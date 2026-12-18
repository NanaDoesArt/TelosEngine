#pragma once

#include "RHIBackend.h"

// NRI provider for Vulkan and Direct3D. This type and its implementation stay
// private to Engine::RHI; no NRI declarations cross the module boundary.
class FNRIBackend final : public IRHIBackend
{
public:
    const char* GetName() const override { return "NRI"; }
    bool SupportsAPI(ERHIGraphicsAPI API) const override;
    int32_t GetPriority() const override { return 100; }
    TUniquePtr<IRHIDevice> CreateDevice() override;
};
