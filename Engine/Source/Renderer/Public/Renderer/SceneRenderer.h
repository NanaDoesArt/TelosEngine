#pragma once

#include "RendererAPI.h"
#include "Renderer/SceneViewFamily.h"
#include "Containers/Array.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/ShaderProgramFactory.h"

struct FRenderContext;

// Scene renderer consumes a view family and submits scene work through RenderCore.
// It does not own the target, the views, or any RHI device/backend objects.
class Renderer_API FSceneRenderer
{
public:
    FSceneRenderer() = default;
    ~FSceneRenderer();

    FSceneRenderer(const FSceneRenderer&) = delete;
    FSceneRenderer& operator=(const FSceneRenderer&) = delete;

    void RenderViewFamily(FRenderContext& Context, const FSceneViewFamily& ViewFamily);

private:
    struct FCachedProgram
    {
        uint64_t PrimitiveId = 0;
        FShaderProgramSourceDesc SourceDesc;
        TUniquePtr<FShaderProgram> Program;
    };

    FShaderProgram* FindOrCreateProgram(
        FRenderContext& Context,
        const struct FScenePrimitive& Primitive);

    TArray<FCachedProgram> CachedPrograms;
    bool bLoggedInitialSceneState = false;
};
