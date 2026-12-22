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
#include "RenderCore/ShaderProgramFactory.h"
#include "Templates/SmartPointer.h"

#include <chrono>

struct FScenePrimitive;

// Scene rendering receives a target and a view-local command context. This contract
// belongs to Renderer; it is deliberately unrelated to Surface composition.
struct FSceneRenderContext
{
    FRenderTargetResource& Target;
    FIntRect ViewportRect;
    FRenderPass& Pass;
    float DeltaSeconds = 0.0f;
    IShaderProgramFactory* ShaderPrograms = nullptr;
    bool bEnableStats = false;
};

class Renderer_API FSceneRenderer
{
public:
    FSceneRenderer() = default;
    ~FSceneRenderer();

    FSceneRenderer(const FSceneRenderer&) = delete;
    FSceneRenderer& operator=(const FSceneRenderer&) = delete;

    void RenderViewFamily(FSceneRenderContext& Context, const FSceneViewFamily& ViewFamily);

private:
    struct FCachedProgram
    {
        FShaderProgramSourceDesc SourceDesc;
        TSharedPtr<FShaderProgram> Program;
        uint64_t LastUsed = 0;
    };

    TSharedPtr<FShaderProgram> FindOrCreateProgram(
        FSceneRenderContext& Context,
        const struct FScenePrimitive& Primitive);

    TArray<FCachedProgram> CachedPrograms;
    // Reused across views/frames to avoid allocating visibility and program
    // resolution arrays every frame.
    TArray<const FScenePrimitive*> VisiblePrimitives;
    TArray<TSharedPtr<FShaderProgram>> ResolvedPrograms;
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
    };
    // Per-view lookup cache for named scene uniforms, cleared each view so raw
    // program pointers never outlive the resolved program array.
    TArray<FSceneProgramBindings> SceneProgramBindings;
    TArray<FMatrix4x4f> InstanceTransformScratch;
    // Reused across views/frames; Clear() keeps packet and binding storage.
    FDrawList DrawList;
    FDrawEmitState EmitState;
    uint64_t ProgramCacheClock = 0;
    // Optional float u_time uniform, accumulated independently per scene renderer.
    float ElapsedTimeSeconds = 0.0f;
    // Last steady-clock sample used to advance ElapsedTimeSeconds. u_time is
    // wall-time based so frame pacing cannot change the rendered result.
    std::chrono::steady_clock::time_point LastElapsedTime =
        std::chrono::steady_clock::now();
    static constexpr uint32_t MaxCachedPrograms = 128;
    bool bLoggedInitialSceneState = false;
    bool bLoggedInstancing = false;

    uint64_t RenderStatsViewCount = 0;
    uint64_t RenderStatsPrimitiveCount = 0;
    uint64_t RenderStatsVisiblePrimitiveCount = 0;
    uint64_t RenderStatsDrawPacketCount = 0;
    uint64_t RenderStatsInstanceCount = 0;
    double RenderStatsVisibilityMs = 0.0;
    double RenderStatsProgramResolveMs = 0.0;
    double RenderStatsPrimitiveSortMs = 0.0;
    double RenderStatsPassSetupMs = 0.0;
    double RenderStatsPacketBuildMs = 0.0;
    double RenderStatsDrawEmitMs = 0.0;
    double RenderStatsPassEndMs = 0.0;
};
