#pragma once
#include "Engine.h"
#include "RenderCore/GPUResources.h"

#include <cstdint>

#include "DefaultEngine.generated.h"

class WObject;
class WPrimitiveComponent;
class FRenderDevice;
class FSceneViewportManager;

class FDefaultSceneContent
{
public:
    bool Initialize(WObject& Owner, FRenderDevice& Device);
    void Shutdown();

private:
    WPrimitiveComponent* PrimitiveComponent = nullptr;
    FShaderUniform ViewProjectionUniform;
};

RCLASS(Config=Engine)
class RDefaultEngine : public REngine
{
    GENERATED()
public:
    Engine_API virtual ~RDefaultEngine() override;

    Engine_API virtual void Init() override;
    Engine_API virtual void Shutdown() override;
    Engine_API virtual void Start() override;
    Engine_API virtual void Tick(const FFrameTime& FrameTime) override;
    Engine_API virtual void PrepareRender(float DeltaSeconds) override;
    Engine_API virtual FRenderThread::FCommand CreateRenderCommand(float DeltaSeconds) override;
    Engine_API virtual void Serialize(FArchive& Ar) override;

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

    TSharedPtr<FSceneViewportManager> SceneViewportManager;
    TUniquePtr<FDefaultSceneContent> DefaultSceneContent;
};
