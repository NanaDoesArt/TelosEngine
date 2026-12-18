#pragma once
#include "Engine.h"
#include "RenderCore/GPUResources.h"

#include <cstdint>

#include "DefaultEngine.generated.h"

class FScene;
class FRenderDevice;
class FSceneViewportManager;

class FDefaultSceneContent
{
public:
    bool Initialize(FScene& Scene, FRenderDevice& Device);
    void Shutdown(FScene& Scene);

private:
    FVertexBuffer VertexBuffer;
    FShaderUniform ViewProjectionUniform;
    uint64_t PrimitiveId = 0;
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
    Engine_API virtual void Render(float DeltaSeconds) override;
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
