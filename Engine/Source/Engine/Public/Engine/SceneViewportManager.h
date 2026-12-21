#pragma once

#include "EngineAPI.h"
#include "Containers/Array.h"
#include "Input/SurfaceInputHandler.h"
#include "Math/IntPoint.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"
#include "Render/SurfaceTextureViewport.h"

class FSceneViewport;
class FRenderDevice;
class FRendererSceneManager;
class SurfaceWindow;
class RWorld;
class IShaderProgramFactory;
struct FSceneViewportDefinition;

class Engine_API FSceneViewportManager final : public ISurfaceInputHandler
{
public:
    FSceneViewportManager() = default;
    ~FSceneViewportManager() override;

    FSceneViewportManager(const FSceneViewportManager&) = delete;
    FSceneViewportManager& operator=(const FSceneViewportManager&) = delete;

    TSharedPtr<FSceneViewport> CreateViewport(
        SurfaceWindow& Window,
        const FSceneViewportDefinition& Definition,
        FRenderDevice& Device,
        IShaderProgramFactory& ShaderPrograms,
        RWorld* InWorld = nullptr);

    bool DestroyViewport(FSceneViewport& Viewport);
    void DestroyAllViewports();
    void PrepareRender(float DeltaSeconds);
    void RenderPrepared(
        FRendererSceneManager& Scenes,
        IShaderProgramFactory* ShaderPrograms,
        bool bEnableRenderStats = false);

    bool OnSurfaceInput(const FApplicationEvent& Event, SurfaceWindow& Window) override;
    void OnSurfaceResize(SurfaceWindow& Window, uint32_t Width, uint32_t Height) override;
    void OnSurfaceWindowDestroyed(SurfaceWindow& Window) override;

    void HandleViewportInput(
        FSceneViewport& Viewport,
        const FApplicationEvent& Event,
        const FIntPoint& LocalPoint);

    FSceneViewport* GetViewportUnderPoint(
        SurfaceWindow& Window,
        float WindowX,
        float WindowY) const;

    FSceneViewport* GetFocusedViewport() const;
    const TArray<TSharedRef<FSceneViewport>>& GetViewports() const { return Viewports; }

private:
    void ClearFocus();
    void SetFocusedViewport(FSceneViewport* Viewport);

    struct FViewportEntry
    {
        TSharedRef<FSceneViewport> Viewport;
        TUniquePtr<FSurfaceTextureViewport> SurfaceLayer;
        SurfaceWindow* Window = nullptr;
        FDelegateHandle InputHandle;
    };

    TArray<FViewportEntry> Entries;
    TArray<TSharedRef<FSceneViewport>> Viewports;
};
