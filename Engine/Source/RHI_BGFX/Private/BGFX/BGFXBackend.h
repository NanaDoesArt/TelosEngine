#pragma once

#include "RHI/RHIBackend.h"

class FBGFXBackend final : public IRHIBackend
{
public:
    const char* GetName() const override { return "BGFX"; }
    bool SupportsAPI(ERHIGraphicsAPI API) const override;
    int32_t GetPriority() const override { return 0; }
    TUniquePtr<IRHIDevice> CreateDevice() override;
};
