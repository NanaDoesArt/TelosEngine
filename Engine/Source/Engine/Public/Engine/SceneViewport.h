#pragma once

#include "EngineAPI.h"
#include "Application/ApplicationEvent.h"
#include "Engine/Viewport.h"
#include "Input/SurfaceInputTarget.h"
#include "Containers/String.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"

class FRenderDevice;
class FRDGBuilder;
class FRenderTargetResource;
class FSceneRenderer;
class FRendererSceneManager;
class FSceneViewportManager;
class IShaderProgramFactory;
class RWorld;
struct FSceneViewportRenderData;

// Engine-owned description of a scene view. Window placement is retained here for
// input mapping and Surface presentation, while rendering uses an independent target.
struct FSceneViewportDefinition
{
    FString DebugName = "SceneViewport";
    FIntRect Rect;
    FLinearColor ClearColor{ 0.07f, 0.09f, 0.12f, 1.0f };
    bool bFillSurface = false;
    int32_t InputPriority = 10;
    ESurfaceInputPolicy InputPolicy = ESurfaceInputPolicy::Handle;
};

class Engine_API FSceneViewport : public FViewport
{
public:
    FSceneViewport();
    ~FSceneViewport() override;

    FSceneViewport(const FSceneViewport&) = delete;
    FSceneViewport& operator=(const FSceneViewport&) = delete;

    bool Create(
        FRenderDevice& Device,
        uint32_t TargetWidth,
        uint32_t TargetHeight,
        const FSceneViewportDefinition& InDefinition);
    void Destroy();

    void SetWorld(RWorld* InWorld);
    RWorld* GetWorld() const;

    bool ResizeTarget(uint32_t Width, uint32_t Height);
    void OnSurfaceResized(uint32_t Width, uint32_t Height);

    bool IsViewportValid() const;
    void SetRenderEnabled(bool bEnabled);
    bool IsRenderEnabled() const { return bRenderEnabled; }
    const FSceneViewportDefinition& GetDefinition() const { return Definition; }
    FTexture* GetSceneTexture() const;

    void SetFocused(bool bInFocused) { bFocused = bInFocused; }
    bool IsFocused() const { return bFocused; }

    bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint& LocalPoint);

    DECLARE_EVENT_TwoParams(FSceneViewport, FOnInput, const FApplicationEvent&, const FIntPoint&);
    FOnInput OnInput;

private:
    friend class FSceneViewportManager;

    // Internal Game Thread snapshot capture and Render Thread consumption.
    bool BuildRenderSnapshot(double TimeSeconds, FSceneViewportRenderData& OutData) const;
    void RenderPreparedScene(
        FRendererSceneManager& Scenes,
        IShaderProgramFactory* ShaderPrograms,
        const FSceneViewportRenderData& RenderData);

    void ClampRectToTarget();
    void ClearSceneTarget();
    void AdvanceStateGeneration();

    FSceneViewportDefinition Definition;
    TUniquePtr<FRenderTargetResource> OwnedTarget;
    TUniquePtr<FSceneRenderer> SceneRenderer;
    TUniquePtr<FRDGBuilder> RenderGraph;
    uint64_t WorldId = 0;
    uint64_t StateGeneration = 1;
    bool bFocused = false;
    bool bRenderEnabled = true;
};
