#pragma once

#include "EngineAPI.h"
#include "Containers/Array.h"
#include "Input/SurfaceInputHandler.h"
#include "Math/IntPoint.h"
#include "Templates/SmartPointer.h"
#include "Delegates/Delegate.h"
#include "Render/SurfaceTextureViewport.h"
#include "Engine/SceneViewport.h"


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

    // Standalone offscreen targets use the same prepared scene-render path,
    // without adding a compositor layer to a window.
    TSharedPtr<FSceneViewport> CreateOffscreenViewport(
        const FSceneViewportDefinition& Definition,
        uint32_t TargetWidth,
        uint32_t TargetHeight,
        FRenderDevice& Device,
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

    void PrepareRender(double TimeSeconds);
    TSharedPtr<FPreparedSceneFrame> TakePreparedFrame();
    void RenderPrepared(
        FRendererSceneManager& Scenes,
        IShaderProgramFactory* ShaderPrograms,
        const TSharedPtr<FPreparedSceneFrame>& PreparedFrame);

    void ClearFocus();
    void SetFocusedViewport(FSceneViewport* Viewport);

    struct FViewportEntry
    {
        TSharedRef<FSceneViewport> Viewport;
        TUniquePtr<FSurfaceTextureViewport> SurfaceLayer;
        SurfaceWindow* Window = nullptr;
        FDelegateHandle InputHandle;
        FDelegateHandle SurfaceInputHandle;
        FDelegateHandle SurfaceFocusHandle;
    };

    TArray<FViewportEntry> Entries;
    TArray<TSharedRef<FSceneViewport>> Viewports;

    // The Engine limits frames in flight to two, so two retained-capacity buffers
    // are sufficient to keep one snapshot writable while the other is consumed.
    TSharedPtr<FPreparedSceneFrame> PreparedFrameBuffers[2];
    TSharedPtr<FPreparedSceneFrame> CurrentPreparedFrame;
    uint32_t NextPreparedFrameIndex = 0;
};
