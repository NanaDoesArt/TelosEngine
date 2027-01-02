#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Input/SurfaceInputTarget.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Content/SurfaceCoordinateSpace.h"

// Owns focus, hover, modal routing, and native-pointer capture for one Surface window.
// It is deliberately independent from composition order and viewport lifetime.
class Surface_API FSurfaceInputRouter
{
public:
    void AddInputTarget(ISurfaceInputTarget& Target);
    bool RemoveInputTarget(ISurfaceInputTarget& Target);

    // Physical coordinates retain subpixel precision until the logical-space
    // conversion is complete. The integer overload remains for discrete callers.
    bool RouteSurfaceInput(
        const FApplicationEvent& Event,
        const FVector2f& SurfacePoint,
        bool bPointerCaptured = false);
    bool RouteSurfaceInput(
        const FApplicationEvent& Event,
        const FIntPoint& SurfacePoint,
        bool bPointerCaptured = false);

    ISurfaceInputTarget* GetFocusedInputTarget() const { return FocusedTarget; }
    ISurfaceInputTarget* GetCapturedInputTarget() const { return CapturedTarget; }

    bool FocusInputTarget(ISurfaceInputTarget& Target);
    void ClearInputFocus();
    bool CaptureFocusedTarget();
    bool CapturePointer(ISurfaceInputTarget& Target);
    void ReleasePointerCapture(ISurfaceInputTarget* Target = nullptr);
    bool ConsumePointerCaptureReleaseRequest();

    void SetCoordinateSpace(const FSurfaceCoordinateSpace& InCoordinateSpace);
    const FSurfaceCoordinateSpace& GetCoordinateSpace() const { return CoordinateSpace; }

private:
    void SetFocusedTarget(ISurfaceInputTarget* Target);
    void SetHoveredTarget(ISurfaceInputTarget* Target);
    void UpdateModalFocus(ISurfaceInputTarget* ModalTarget);
    bool ContainsInputTarget(const ISurfaceInputTarget* Target) const;
    FIntPoint ToLogicalPoint(const FVector2f& SurfacePoint) const;

    TArray<ISurfaceInputTarget*> InputTargets;
    ISurfaceInputTarget* FocusedTarget = nullptr;
    ISurfaceInputTarget* CapturedTarget = nullptr;
    ISurfaceInputTarget* HoveredTarget = nullptr;
    ISurfaceInputTarget* ActiveModalTarget = nullptr;
    ISurfaceInputTarget* FocusBeforeModal = nullptr;
    bool bCaptureReleaseRequested = false;
    uint64_t FocusChangeSerial = 0;
    uint64_t HoverChangeSerial = 0;
    FSurfaceCoordinateSpace CoordinateSpace;
};
