#pragma once
#include "EngineAPI.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Math/Math.h"

#include "CameraComponent.generated.h"

// Camera component attached through the RObject outer/ownership hierarchy.
RCLASS()
class Engine_API WCameraComponent final : public WSceneComponent
{
    GENERATED()
public:
    WCameraComponent();

    void SetActive(bool b) { bActive = b; }
    bool IsActive() const { return bActive; }

""    void SetFieldOfView(float v) { FieldOfView = v; }
    float GetFieldOfView() const { return FieldOfView; }
    void SetClipPlanes(float n, float f) { NearClipPlane = n; FarClipPlane = f; }
    float GetNearClipPlane() const { return NearClipPlane; }
    float GetFarClipPlane() const { return FarClipPlane; }

protected:
    void OnRegister() override;
    void OnUnregister() override;

private:
    float FieldOfView = 90.0f, NearClipPlane = 0.1f, FarClipPlane = 10000.0f;
    bool bActive = true;
};
