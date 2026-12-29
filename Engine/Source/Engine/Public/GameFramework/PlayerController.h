#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "PlayerController.generated.h"

class WPlayerUnit;
class RPlayer;

RCLASS()
class Engine_API WPlayerController : public WObject
{
    GENERATED()
public:
    ~WPlayerController() override;
    bool IsWorldPersistent() const override { return false; }
    void Possess(WPlayerUnit* InUnit);
    void UnPossess();
    WPlayerUnit* GetControlledUnit() const { return ControlledUnit; }
    RPlayer* GetPlayer() const { return Player; }
    void SetInputWindowId(FWindowId InWindowId);
    void ProcessInputEvent(const FApplicationEvent& Event);
    virtual void Tick(float DeltaTime) override;
    void SetMoveSpeed(float InSpeed) { MoveSpeed = InSpeed > 0.0f ? InSpeed : 0.0f; }
    float GetMoveSpeed() const { return MoveSpeed; }
    void SetLookSensitivity(float InSensitivity) { LookSensitivity = InSensitivity; }
    bool IsKeyDown(EKey Key) const;
private:
    friend class RPlayer;
    void SetPlayer(RPlayer* InPlayer);
    void SetMouseCapture(bool bCapture);
    RPlayer* Player = nullptr;
    WPlayerUnit* ControlledUnit = nullptr;
    FWindowId InputWindowId = InvalidWindowId;
    TArray<EKey> PressedKeys;
    float MoveSpeed = 5.0f;
    float LookSensitivity = 0.15f;
    // The pointer remains available to Surface UI until gameplay receives a click.
    bool bWantsMouseCapture = false;
    bool bMouseCaptured = false;
};
