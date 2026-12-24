#pragma once

#include "Engine/DefaultEngine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstance.h"
#include "RenderTestAPI.h"
#include "Containers/Array.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/Texture.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Templates/SharedObjectPtr.h"
#include "Templates/SmartPointer.h"

#include "RenderTestEngine.generated.h"

class WStaticMeshComponent;

RCLASS(Config=Engine)
class RenderTest_API RRenderTestEngine : public RDefaultEngine
{
    GENERATED()

public:
    virtual ~RRenderTestEngine() override;

    virtual void Init() override;
    virtual void Tick(const FFrameTime& FrameTime) override;
    virtual void Shutdown() override;

private:
    RPROPERTY(Config)
    bool ContinuousOffscreenStress = false;

    RPROPERTY(Config)
    bool UniformAllocatorStress = false;

    bool InitializeTestAssets();
    bool InitializeRenderTests();
    bool RunShaderValidationTests();
    bool InitializeGraphicsResources();
    bool CreatePrimitiveGrid();
    bool InitializeComputeTest();
    bool RunCopyQueueTest();
    bool RunVisualTests();
    bool ReplaceVertexBuffer();
    bool ReplaceIndexBuffer();
    bool ReplaceTexture();
    bool ReplaceProgram();
    bool CreateTestProgram(
        FShaderProgram& OutProgram,
        const FShaderProgramSourceDesc& Source);
    bool CreateTestTexture(FTexture& OutTexture);
    bool RenderOffscreenTarget(FRenderTargetResource& Target, uint32_t DrawCount);
    bool ValidateOffscreenReadback(FRenderTargetResource& Target);

    TSharedPtr<FVertexBuffer> TestVertexBuffer;
    TSharedPtr<FIndexBuffer> TestIndexBuffer;
    TSharedPtr<FShaderProgram> TestProgram;
    TSharedPtr<FTexture> TestTexture;

    FShaderUniform ViewProjectionUniform;
    FShaderUniform WorldTransformsUniform;
    FShaderUniform BaseColorSampler;

    TArray<WStaticMeshComponent*> TestPrimitives;

    TSharedObjectPtr<RStaticMesh> ReferenceMesh;
    TSharedObjectPtr<RStaticMesh> StressMesh;
    TSharedObjectPtr<RStaticMesh> VertexReplacementMesh;
    TSharedObjectPtr<RStaticMesh> IndexReplacementMesh;
    TSharedObjectPtr<RTexture2D> NeutralTextureAsset;
    TSharedObjectPtr<RTexture2D> AccentTextureAsset;
    TSharedObjectPtr<RMaterialInstance> SceneMaterial;
    TSharedObjectPtr<RMaterialInstance> TextureReplacementMaterial;
    TSharedObjectPtr<RMaterialInstance> ShaderReplacementMaterial;
    TUniquePtr<FRenderTargetResource> OffscreenTargetA;
    TUniquePtr<FRenderTargetResource> OffscreenTargetB;
    TUniquePtr<FComputePass> ComputePass;

    uint64_t TestFrameNumber = 0;
    double TestTimeSeconds = 0.0;
    bool bRenderTestsInitialized = false;
    bool bOffscreenReadbackAttempted = false;
};
