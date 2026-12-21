#pragma once

#include "Engine/DefaultEngine.h"
#include "Containers/Array.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/Texture.h"
#include "Templates/SmartPointer.h"

#include "RenderTestEngine.generated.h"

class WPrimitiveComponent;

RCLASS()
class RenderTest_API RRenderTestEngine : public RDefaultEngine
{
    GENERATED()

public:
    RenderTest_API virtual ~RRenderTestEngine() override;

    RenderTest_API virtual void Init() override;
    RenderTest_API virtual void Tick(const FFrameTime& FrameTime) override;
    RenderTest_API virtual void Shutdown() override;

private:
    bool InitializeRenderTests();
    bool InitializeGraphicsResources();
    bool CreatePrimitiveGrid();
    bool InitializeComputeTest();
    bool RunCopyQueueTest();
    bool ReplaceVertexBuffer();
    bool ReplaceTexture();
    bool ReplaceProgram();
    bool CreateTestProgram(FShaderProgram& OutProgram);
    bool CreateTestTexture(FTexture& OutTexture);
    bool RenderOffscreenTarget(FRenderTargetResource& Target, uint32_t DrawCount);

    TSharedPtr<FVertexBuffer> TestVertexBuffer;
    TSharedPtr<FShaderProgram> TestProgram;
    TSharedPtr<FTexture> TestTexture;

    FShaderUniform ViewProjectionUniform;
    FShaderUniform WorldTransformUniform;
    FShaderUniform BaseColorSampler;

    TArray<WPrimitiveComponent*> TestPrimitives;
    TUniquePtr<FRenderTargetResource> OffscreenTargetA;
    TUniquePtr<FRenderTargetResource> OffscreenTargetB;
    TUniquePtr<FComputePass> ComputePass;

    uint64_t TestFrameNumber = 0;
    bool bRenderTestsInitialized = false;
};
