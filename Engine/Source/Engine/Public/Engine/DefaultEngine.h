#pragma once
#include "Engine.h"
#include "Math/IntPoint.h"

#include <cstdint>

#include "DefaultEngine.generated.h"

RCLASS(Config=Engine)
class Engine_API RDefaultEngine : public REngine
{
    GENERATED()
public:
    virtual ~RDefaultEngine() override;

    virtual void Init() override;

    const FString& GetWindowTitle() const { return WindowTitle; }
    int32_t GetWindowWidth() const { return WindowWidth; }
    int32_t GetWindowHeight() const { return WindowHeight; }
    FIntPoint GetGameResolution() const
    {
        return GameResolutionWidth > 0 && GameResolutionHeight > 0
            ? FIntPoint(GameResolutionWidth, GameResolutionHeight)
            : FIntPoint(0, 0);
    }
    virtual ERenderGraphicsAPI GetGraphicsAPI() const override { return GraphicsAPI; }
    virtual bool GetVSync() const override { return VSync; }
    virtual bool GetEnableRHIValidation() const override { return EnableRHIValidation; }
    virtual bool GetEnableRenderStats() const override { return EnableRenderStats; }

private:
    RPROPERTY(Config)
    FString StartupWorldPackage;

    RPROPERTY(Config)
    FString WindowTitle = FString("Telos Engine");

    RPROPERTY(Config)
    int32_t WindowWidth = 1280;

    RPROPERTY(Config)
    int32_t WindowHeight = 720;

    // Zero selects the native drawable size. Set both dimensions to request an
    // independent scene and Surface UI resolution.
    RPROPERTY(Config)
    int32_t GameResolutionWidth = 0;

    RPROPERTY(Config)
    int32_t GameResolutionHeight = 0;

    RPROPERTY(Config)
    bool VSync = false;

    RPROPERTY(Config)
    ERenderUpscalingFilter UpscalingFilter = ERenderUpscalingFilter::Bilinear;

    // API validation is independent of the C++ build configuration.
    RPROPERTY(Config)
    bool EnableRHIValidation = false;

    // Logs rolling Game/Render Thread and scene-renderer CPU timings.
    RPROPERTY(Config)
    bool EnableRenderStats = false;

    RPROPERTY(Config)
    ERenderGraphicsAPI GraphicsAPI = ERenderGraphicsAPI::Default;

    virtual void CreateMainEngineWindow();
};
