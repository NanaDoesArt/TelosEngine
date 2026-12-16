#pragma once

#include "RHI/RHIBackend.h"

class FBGFXBackend final : public IRHIBackend
{
public:
    const char* GetName() const override { return "BGFX"; }
    TUniquePtr<IRHIDevice> CreateDevice() override;
};
