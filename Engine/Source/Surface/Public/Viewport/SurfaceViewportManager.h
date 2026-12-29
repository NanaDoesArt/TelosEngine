#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Input/SurfaceInputTarget.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"

class FSurfaceCompositor;
class ISurfaceViewport;

class Surface_API FSurfaceViewportManager
{
public:
    explicit FSurfaceViewportManager(FSurfaceCompositor& InCompositor);
    ~FSurfaceViewportManager();

    FSurfaceViewportManager(const FSurfaceViewportManager&) = delete;
    FSurfaceViewportManager& operator=(const FSurfaceViewportManager&) = delete;

    void AddViewport(ISurfaceViewport& Viewport);
    void AddInputTarget(ISurfaceInputTarget& Target);
    bool RemoveInputTarget(ISurfaceInputTarget& Target);
    bool RemoveViewport(ISurfaceViewport& Viewport);
    void RemoveAllViewports();

    bool ContainsViewport(const ISurfaceViewport* Viewport) const;
    const TArray<ISurfaceViewport*>& GetViewports() const { return Viewports; }
    bool RouteSurfaceInput(const FApplicationEvent& Event, const FIntPoint& SurfacePoint, bool bPointerCaptured = false);
    ISurfaceInputTarget* GetFocusedInputTarget() const { return FocusedTarget; }
    ISurfaceInputTarget* GetCapturedInputTarget() const { return CapturedTarget; }
    bool FocusInputTarget(ISurfaceInputTarget& Target);
    void ClearInputFocus();
    bool CaptureFocusedTarget();
    bool CapturePointer(ISurfaceInputTarget& Target);
    void ReleasePointerCapture(ISurfaceInputTarget* Target = nullptr);
    bool ConsumePointerCaptureReleaseRequest();
    void ResizeViewports(const FIntPoint& NewSurfaceSize);
    void SetCoordinateSpace(const FIntPoint& PhysicalSize, const FIntPoint& LogicalSize);

private:
    int32_t FindInsertIndex(int32_t SortOrder) const;
    void SetFocusedTarget(ISurfaceInputTarget* Target);
    void SetHoveredTarget(ISurfaceInputTarget* Target);
    void UpdateModalFocus(ISurfaceInputTarget* ModalTarget);
    bool ContainsInputTarget(const ISurfaceInputTarget* Target) const;
    FIntPoint ToLogicalPoint(const FIntPoint& SurfacePoint) const;

    FSurfaceCompositor& Compositor;
    TArray<ISurfaceViewport*> Viewports;
    TArray<ISurfaceInputTarget*> InputTargets;
    ISurfaceInputTarget* FocusedTarget = nullptr;
    ISurfaceInputTarget* CapturedTarget = nullptr;
    ISurfaceInputTarget* HoveredTarget = nullptr;
    ISurfaceInputTarget* ActiveModalTarget = nullptr;
    ISurfaceInputTarget* FocusBeforeModal = nullptr;
    bool bCaptureReleaseRequested = false;
    FIntPoint PhysicalSize;
    FIntPoint LogicalSize;
};
