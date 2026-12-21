#pragma once

#include "EngineAPI.h"
#include "Containers/Array.h"
#include "Input/SurfaceInputHandler.h"
#include "Math/IntPoint.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"
#include "Render/SurfaceTextureViewport.h"
#include "Engine/SceneViewport.h"

#include <memory>

class FSceneViewport;
class FRenderDevice;
class FRendererSceneManager;
class SurfaceWindow;
class RWorld;
class IShaderProgramFactory;

struct FPreparedSceneFrame;

class Engine_API FSceneViewportManager final : public ISurfaceInputHandler
{
public:
    FSceneViewportManager();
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
    friend class REngine;

    void PrepareRender(float DeltaSeconds);
    std::shared_ptr<FPreparedSceneFrame> TakePreparedFrame();
    void RenderPrepared(
        FRendererSceneManager& Scenes,
        IShaderProgramFactory* ShaderPrograms,
        const std::shared_ptr<FPreparedSceneFrame>& PreparedFrame,
        bool bEnableRenderStats = false);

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

    // The Engine limits frames in flight to two, so two retained-capacity buffers
    // are sufficient to keep one snapshot writable while the other is consumed.
    std::shared_ptr<FPreparedSceneFrame> PreparedFrameBuffers[2];
    std::shared_ptr<FPreparedSceneFrame> CurrentPreparedFrame;
    uint32_t NextPreparedFrameIndex = 0;
};
