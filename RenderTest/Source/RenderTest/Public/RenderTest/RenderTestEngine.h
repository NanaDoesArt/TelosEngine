#pragma once

#include "Engine/DefaultEngine.h"
#include "Engine/SceneViewport.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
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

    // Select an isolated World containing a single cube and two lights. This
    // takes precedence over the benchmark and stress-test fixtures.
    RPROPERTY(Config)
    bool ShowLightingCubeScene = true;

    // When enabled, run only the single-draw 20-million-triangle mesh benchmark.
    // Disable to run the normal scene/material/resource stress and visual suites.
    RPROPERTY(Config)
    bool SingleMeshTriangleBenchmark = true;

    bool InitializeLightingCubeScene();
    bool InitializeTestAssets();
    bool InitializeRenderTests();
    bool RunShaderValidationTests();
    bool InitializeGraphicsResources();
    bool CreatePrimitiveGrid();
    bool CreateSingleMeshTriangleBenchmark();
    bool InitializeOffscreenViewports();
    bool InitializeComputeTest();
    bool RunCopyQueueTest();
    bool RunVisualTests();
    bool ReplaceVertexBuffer();
    bool ReplaceIndexBuffer();
    bool ReplaceTexture();
    bool ReplaceProgram();
    bool ValidateOffscreenReadback(FSceneViewport& Viewport);

    TSharedPtr<FVertexBuffer> TestVertexBuffer;
    TSharedPtr<FIndexBuffer> TestIndexBuffer;
    TArray<WStaticMeshComponent*> TestPrimitives;

    TSharedObjectPtr<RStaticMesh> SingleMeshBenchmarkMesh;
    TSharedObjectPtr<RStaticMesh> ReferenceMesh;
    TSharedObjectPtr<RMaterial> ReferenceVertexColorMaterial;
    TSharedObjectPtr<RStaticMesh> StressMesh;
    TSharedObjectPtr<RStaticMesh> VertexReplacementMesh;
    TSharedObjectPtr<RStaticMesh> IndexReplacementMesh;
    TSharedObjectPtr<RTexture2D> NeutralTextureAsset;
    TSharedObjectPtr<RTexture2D> AccentTextureAsset;
    TSharedObjectPtr<RMaterial> LightingCubeMaterial;
    TSharedObjectPtr<RMaterial> LightingShadowMaterial;
    TSharedObjectPtr<RMaterialInstance> SceneMaterial;
    TSharedObjectPtr<RMaterialInstance> TextureReplacementMaterial;
    TSharedObjectPtr<RMaterialInstance> ShaderReplacementMaterial;
    TSharedPtr<FSceneViewport> OffscreenViewportA;
    TSharedPtr<FSceneViewport> OffscreenViewportB;
    TUniquePtr<FComputePass> ComputePass;

    uint64_t TestFrameNumber = 0;
    bool bRenderTestsInitialized = false;
    bool bOffscreenReadbackAttempted = false;
};
