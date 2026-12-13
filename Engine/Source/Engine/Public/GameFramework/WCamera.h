#pragma once

#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "Math/Math.h"
#include "WCamera.generated.h"

// Camera state is gameplay/world state. The renderer receives only the matrices
// copied into FSceneView; it never retains this object.
RCLASS()
class Engine_API WCamera final : public WObject
{
    GENERATED()

public:
    void SetActive(bool bInActive) { bActive = bInActive; }
    bool IsActive() const { return bActive; }

    void SetWorldLocation(const FVector3f& InLocation) { Location = InLocation; }
    const FVector3f& GetWorldLocation() const { return Location; }

    // Unreal-style degrees: pitch about +Y, yaw about +Z, roll about +X.
    void SetWorldRotation(const FVector3f& InPitchYawRoll) { Rotation = InPitchYawRoll; }
    const FVector3f& GetWorldRotation() const { return Rotation; }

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
    FVector3f Location = FVector3f::ZeroVector;
    FVector3f Rotation = FVector3f::ZeroVector;
    float FieldOfView = 90.0f;
    float NearClipPlane = 0.1f;
    float FarClipPlane = 10000.0f;
    bool bActive = true;
};
