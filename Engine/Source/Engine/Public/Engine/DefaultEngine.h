#pragma once
#include "Engine.h"

#include <cstdint>

#include "DefaultEngine.generated.h"

RCLASS(Config=Engine)
class RDefaultEngine : public REngine
{
    GENERATED()
public:
    Engine_API virtual ~RDefaultEngine() override;

    Engine_API virtual void Init() override;

    const FString& GetWindowTitle() const { return WindowTitle; }
    int32_t GetWindowWidth() const { return WindowWidth; }
    int32_t GetWindowHeight() const { return WindowHeight; }
    virtual ERenderGraphicsAPI GetGraphicsAPI() const override { return GraphicsAPI; }

private:
    RPROPERTY(Config)
    FString WindowTitle = FString("Telos Engine");

    RPROPERTY(Config)
    int32_t WindowWidth = 1280;

    RPROPERTY(Config)
    int32_t WindowHeight = 720;

    RPROPERTY(Config)
    ERenderGraphicsAPI GraphicsAPI = ERenderGraphicsAPI::Default;

    Engine_API virtual void CreateDefaultEngineWindow();
};
