#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "GameFramework/Component.h"
#include "Math/Math.h"
#include "Camera.generated.h"

// Standalone camera world object.
RCLASS()
class Engine_API WCamera final : public WObject
{
    GENERATED()
public:
    void SetActive(bool b) { bActive = b; }
    bool IsActive() const { return bActive; }
    void SetWorldLocation(const FVector3f& v) { Location = v; }
    const FVector3f& GetWorldLocation() const { return Location; }
    void SetWorldRotation(const FVector3f& v) { Rotation = v; }
    const FVector3f& GetWorldRotation() const { return Rotation; }
    void SetFieldOfView(float v) { FieldOfView = v; }
    float GetFieldOfView() const { return FieldOfView; }
    void SetClipPlanes(float n, float f) { NearClipPlane = n; FarClipPlane = f; }
    float GetNearClipPlane() const { return NearClipPlane; }
    float GetFarClipPlane() const { return FarClipPlane; }
private:
    FVector3f Location = FVector3f::ZeroVector;
    FVector3f Rotation = FVector3f::ZeroVector;
    float FieldOfView = 90.0f, NearClipPlane = 0.1f, FarClipPlane = 10000.0f;
    bool bActive = true;
};

// Camera component attached through the RObject outer/ownership hierarchy.
RCLASS()
class Engine_API WCameraComponent final : public WComponent
{
    GENERATED()
public:
    void SetActive(bool b) { bActive = b; }
    bool IsActive() const { return bActive; }
    void SetRelativeLocation(const FVector3f& v) { RelativeLocation = v; }
    const FVector3f& GetRelativeLocation() const { return RelativeLocation; }
    FVector3f GetWorldLocation() const;
    void SetRelativeRotation(const FVector3f& v) { RelativeRotation = v; }
    const FVector3f& GetRelativeRotation() const { return RelativeRotation; }
    FVector3f GetWorldRotation() const;
    void SetFieldOfView(float v) { FieldOfView = v; }
    float GetFieldOfView() const { return FieldOfView; }
    void SetClipPlanes(float n, float f) { NearClipPlane = n; FarClipPlane = f; }
    float GetNearClipPlane() const { return NearClipPlane; }
    float GetFarClipPlane() const { return FarClipPlane; }
private:
    FVector3f RelativeLocation = FVector3f(0.0f, 0.0f, 1.6f);
    FVector3f RelativeRotation = FVector3f::ZeroVector;
    float FieldOfView = 90.0f, NearClipPlane = 0.1f, FarClipPlane = 10000.0f;
    bool bActive = true;
};
