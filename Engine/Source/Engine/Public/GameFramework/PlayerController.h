#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "PlayerController.generated.h"

class WPlayerUnit;

RCLASS()
class Engine_API WPlayerController : public WObject
{
    GENERATED()
public:
    void Possess(WPlayerUnit* InUnit);
    void UnPossess();
    WPlayerUnit* GetControlledUnit() const { return ControlledUnit; }
    void SetInputWindowId(FWindowId InWindowId);
    void ProcessInputEvent(const FApplicationEvent& Event);
    virtual void Tick(float DeltaTime) override;
    void SetMoveSpeed(float InSpeed) { MoveSpeed = InSpeed > 0.0f ? InSpeed : 0.0f; }
    float GetMoveSpeed() const { return MoveSpeed; }
    void SetLookSensitivity(float InSensitivity) { LookSensitivity = InSensitivity; }
    bool IsKeyDown(EKey Key) const;
private:
    void SetMouseCapture(bool bCapture);
    WPlayerUnit* ControlledUnit = nullptr;
    FWindowId InputWindowId = InvalidWindowId;
    TArray<EKey> PressedKeys;
    float MoveSpeed = 5.0f;
    float LookSensitivity = 0.15f;
    bool bWantsMouseCapture = true;
    bool bMouseCaptured = false;
};
