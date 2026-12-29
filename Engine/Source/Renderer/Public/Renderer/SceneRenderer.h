#pragma once

#include "RendererAPI.h"
#include "Renderer/SceneViewFamily.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/IntRect.h"
#include "Math/Math.h"
#include "RenderCore/DrawList.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/RenderGraphResources.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Templates/SmartPointer.h"

struct FScenePrimitive;

// Scene rendering receives a target and a view-local command context. This contract
// belongs to Renderer; it is deliberately unrelated to Surface composition.
struct FSceneRenderContext
{
    FRenderTargetResource& Target;
    FIntRect ViewportRect;
    double TimeSeconds = 0.0;
    IShaderProgramFactory* ShaderPrograms = nullptr;
};

class Renderer_API FSceneRenderer
{
public:
    FSceneRenderer() = default;
    ~FSceneRenderer();

    FSceneRenderer(const FSceneRenderer&) = delete;
    FSceneRenderer& operator=(const FSceneRenderer&) = delete;

    bool PrepareDirectionalShadowPass(
        FSceneRenderContext& Context,
        const FSceneViewFamily& ViewFamily,
        FRenderTargetResource*& OutShadowTarget);

    bool RenderDirectionalShadowPass(
        FSceneRenderContext& Context,
        const FSceneViewFamily& ViewFamily,
        FRDGPassContext& PassContext,
        FRDGTextureRef ShadowDepth);

    bool RenderViewFamily(
        FSceneRenderContext& Context,
        const FSceneViewFamily& ViewFamily,
        FRDGPassContext& PassContext,
        FRDGTextureRef ColorOutput,
        FRDGTextureRef DirectionalShadowDepth = nullptr);

private:
    struct FCachedProgram
    {
        FShaderProgramSourceDesc SourceDesc;
        uint64_t SourceHash = 0;
        bool bUsesMaterialSourceHash = false;
        TSharedPtr<FShaderProgram> Program;
        uint64_t LastUsed = 0;
    };

    FShaderProgram* FindOrCreateProgram(
        FSceneRenderContext& Context,
        const struct FScenePrimitive& Primitive,
        const TSharedPtr<FShaderProgram>*& OutProgramOwner);
    bool EnsureDirectionalShadowFallbackTexture(FRenderDevice& Device);

    TArray<FCachedProgram> CachedPrograms;
    // Reused across views/frames to avoid allocating visibility and program
    // resolution arrays every frame.
    TArray<const FScenePrimitive*> VisiblePrimitives;
    // One raw program pointer per visible primitive, with shared ownership
    // retained once per unique program rather than once per primitive.
    TArray<FShaderProgram*> ResolvedPrograms;
    TArray<int32_t> ResolvedProgramOwnerIndices;
    TArray<TSharedPtr<FShaderProgram>> ResolvedProgramOwners;
    TMap<const FShaderProgram*, int32_t> ResolvedProgramOwnerLookup;
    TArray<int32_t> ScenePrimitiveOrder;
    TArray<int32_t> OrderedPrimitiveIndices;
    struct FSceneSortEntry
    {
        uint64_t Key = 0;
        int32_t Index = 0;
    };
    TArray<FSceneSortEntry> SceneSortEntries;
    TMap<const FShaderProgram*, uint64_t> ProgramSortGenerations;
    struct FSceneProgramBindings
    {
        const FShaderProgram* Program = nullptr;
        FShaderUniform* TimeUniform = nullptr;
        FShaderUniform* InstanceTransformsUniform = nullptr;
        FShaderUniform* ViewProjectionUniform = nullptr;
        FShaderUniform* ViewPositionUniform = nullptr;
        FShaderUniform* LightCountUniform = nullptr;
        FShaderUniform* LightPositionTypeUniform = nullptr;
        FShaderUniform* LightDirectionIntensityUniform = nullptr;
        FShaderUniform* LightColorRadiusUniform = nullptr;
        FShaderUniform* DirectionalShadowViewProjectionUniform = nullptr;
        FShaderUniform* HasDirectionalShadowUniform = nullptr;
        FShaderUniform* DirectionalShadowMapUniform = nullptr;
    };
    // Per-view lookup cache for named scene uniforms, cleared each view so raw
    // program pointers never outlive the resolved program array.
    TArray<FSceneProgramBindings> SceneProgramBindings;
    TArray<FMatrix4x4f> InstanceTransformScratch;
    // Per-worker result arrays retain their backing capacity across view submissions.
    TArray<TArray<const FScenePrimitive*>> GatherTaskResults;

    TUniquePtr<FRenderTargetResource> DirectionalShadowTarget;
    TUniquePtr<FTexture> DirectionalShadowFallbackTexture;
    const FRenderDevice* DirectionalShadowFallbackDevice = nullptr;
    TSharedPtr<FShaderProgram> DirectionalShadowProgram;
    FShaderUniform DirectionalShadowViewProjectionUniform;
    FShaderUniform DirectionalShadowWorldTransformUniform;
    FSceneView PreparedDirectionalShadowView;
    uint64_t PreparedDirectionalShadowSceneId = 0;
    bool bPreparedDirectionalShadow = false;
    bool bPreparedDirectionalShadowHasLight = false;
    bool bDirectionalShadowProgramInitializationAttempted = false;
    bool bDirectionalShadowTargetCreationFailed = false;
    bool bDirectionalShadowFallbackInitializationAttempted = false;
    TArray<const FScenePrimitive*> ShadowVisiblePrimitives;
    FDrawList ShadowDrawList;
    FDrawEmitState ShadowEmitState;

    // Cache visibility, program resolution and ordering only for the common
    // single-view path. Draw packets and per-frame uniforms are always rebuilt.
    bool bHasPreparedView = false;
    uint64_t PreparedSceneInstanceId = 0;
    uint64_t PreparedSceneRevision = 0;
    const FRenderDevice* PreparedRenderDevice = nullptr;
    const IShaderProgramFactory* PreparedShaderPrograms = nullptr;
    FIntRect PreparedViewRect;
    uint32_t PreparedVisibilityMask = 0;
    FMatrix4x4f PreparedViewProjectionMatrix;
    uint32_t PreparedResolvedProgramCount = 0;
    int32_t PreparedReorderablePrimitiveCount = 0;
    TArray<uint64_t> PreparedProgramResourceGenerations;
    TArray<uint64_t> PreparedProgramParameterVersions;

    // Reused across views/frames; Clear() keeps packet and binding storage.
    FDrawList DrawList;
    FDrawEmitState EmitState;
    uint64_t ProgramCacheClock = 0;
    uint64_t PerformanceDiagnosticFrame = 0;
    static constexpr uint32_t MaxCachedPrograms = 128;
};
