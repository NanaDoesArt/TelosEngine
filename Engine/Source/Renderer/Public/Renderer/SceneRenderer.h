#pragma once

#include "RendererAPI.h"
#include "Renderer/SceneViewFamily.h"
#include "Containers/Array.h"
#include "Math/IntRect.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Templates/SmartPointer.h"

// Scene rendering receives a target and a view-local command context. This contract
// belongs to Renderer; it is deliberately unrelated to Surface composition.
struct FSceneRenderContext
{
    FRenderTargetResource& Target;
    FIntRect ViewportRect;
    FRenderPass& Pass;
    float DeltaSeconds = 0.0f;
    IShaderProgramFactory* ShaderPrograms = nullptr;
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
        uint64_t PrimitiveId = 0;
        FShaderProgramSourceDesc SourceDesc;
        TSharedPtr<FShaderProgram> Program;
    };

    TSharedPtr<FShaderProgram> FindOrCreateProgram(
        FSceneRenderContext& Context,
        const struct FScenePrimitive& Primitive);

    TArray<FCachedProgram> CachedPrograms;
    bool bLoggedInitialSceneState = false;
};
