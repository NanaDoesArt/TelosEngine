#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "GameFramework/Components/Component.h"
#include "Math/Math.h"

#include "CameraComponent.generated.h"

// Camera component attached through the RObject outer/ownership hierarchy.
RCLASS()
class Engine_API WCameraComponent final : public WComponent
{
    GENERATED()
public:
    void SetActive(bool b) { bActive = b; }
    bool IsActive() const { return bActive; }

    void SetRelativeTransform(const FTransform3f& InTransform) { RelativeTransform = InTransform; }
    const FTransform3f& GetRelativeTransform() const { return RelativeTransform; }

    void SetRelativeLocation(const FVector3f& v) { RelativeTransform.Translation = v; }
    const FVector3f& GetRelativeLocation() const { return RelativeTransform.Translation; }
    FVector3f GetWorldLocation() const;

    void SetRelativeRotation(const FVector3f& v) { RelativeTransform.RotationDegrees = v; }
    const FVector3f& GetRelativeRotation() const { return RelativeTransform.RotationDegrees; }
    FVector3f GetWorldRotation() const;

    void SetFieldOfView(float v) { FieldOfView = v; }
    float GetFieldOfView() const { return FieldOfView; }
    void SetClipPlanes(float n, float f) { NearClipPlane = n; FarClipPlane = f; }
    float GetNearClipPlane() const { return NearClipPlane; }
    float GetFarClipPlane() const { return FarClipPlane; }

private:
    FTransform3f RelativeTransform = []()
    {
        FTransform3f Result;
        Result.Translation = FVector3f(0.0f, 0.0f, 1.6f);
        return Result;
    }();
    float FieldOfView = 90.0f, NearClipPlane = 0.1f, FarClipPlane = 10000.0f;
    bool bActive = true;
};
