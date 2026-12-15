#pragma once

#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "Math/Math.h"
#include "Camera.generated.h"

// Camera state belongs to an owning world object. The renderer only consumes
// the resolved world transform and projection settings.
RCLASS()
class Engine_API WCameraComponent final : public WComponent
{
    GENERATED()

public:
    void SetActive(bool bInActive) { bActive = bInActive; }
    bool IsActive() const { return bActive; }

    void SetRelativeLocation(const FVector3f& InLocation) { RelativeLocation = InLocation; }
    const FVector3f& GetRelativeLocation() const { return RelativeLocation; }
    FVector3f GetWorldLocation() const;

    // Pitch, yaw, roll in degrees.
    void SetRelativeRotation(const FVector3f& InRotation) { RelativeRotation = InRotation; }
    const FVector3f& GetRelativeRotation() const { return RelativeRotation; }
    FVector3f GetWorldRotation() const;

    void SetFieldOfView(float InFieldOfView) { FieldOfView = InFieldOfView; }
    float GetFieldOfView() const { return FieldOfView; }
    void SetClipPlanes(float InNear, float InFar)
    {
        NearClipPlane = InNear;
        FarClipPlane = InFar;
    }
    float GetNearClipPlane() const { return NearClipPlane; }
    float GetFarClipPlane() const { return FarClipPlane; }

private:
    FVector3f RelativeLocation = FVector3f(0.0f, 0.0f, 1.6f);
    FVector3f RelativeRotation = FVector3f::ZeroVector;
    float FieldOfView = 90.0f;
    float NearClipPlane = 0.1f;
    float FarClipPlane = 10000.0f;
    bool bActive = true;
};
