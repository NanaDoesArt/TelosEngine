#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "GameFramework/Components/Component.h"
#include "Math/Math.h"
#include "Camera.generated.h"

// Standalone camera world object.
RCLASS()
class Engine_API WCamera final : public WObject
{
    GENERATED()
public:
    void Serialize(FArchive& Ar) override;

    void SetActive(bool b) { bActive = b; }
    bool IsActive() const { return bActive; }

    void SetWorldTransform(const FTransform3f& InTransform) { Transform = InTransform; }
    const FTransform3f& GetWorldTransform() const { return Transform; }

    void SetWorldLocation(const FVector3f& v) { Transform.Translation = v; }
    const FVector3f& GetWorldLocation() const { return Transform.Translation; }
    void SetWorldRotation(const FRotator3f& Rotation) { Transform.Rotation = Rotation; }
    const FRotator3f& GetWorldRotation() const { return Transform.Rotation; }

    void SetFieldOfView(float v) { FieldOfView = v; }
    float GetFieldOfView() const { return FieldOfView; }
    void SetClipPlanes(float n, float f) { NearClipPlane = n; FarClipPlane = f; }
    float GetNearClipPlane() const { return NearClipPlane; }
    float GetFarClipPlane() const { return FarClipPlane; }

private:
    FTransform3f Transform;
    float FieldOfView = 90.0f, NearClipPlane = 0.1f, FarClipPlane = 10000.0f;
    bool bActive = true;
};

