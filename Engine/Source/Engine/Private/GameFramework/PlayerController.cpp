#include "GameFramework/PlayerController.h"
#include "Core.h"
#include "GameFramework/Player.h"
#include "GameFramework/PlayerUnit.h"
#include "Application/SurfaceApplication.h"


WPlayerController::~WPlayerController()
{
    UnPossess();
    SetPlayer(nullptr);
}

void WPlayerController::SetPlayer(RPlayer* InPlayer)
{
    if (Player == InPlayer)
        return;

    if (Player && Player->GetPlayerController() == this)
        Player->SetPlayerController(nullptr);

    Player = InPlayer;
}

void WPlayerController::Possess(WPlayerUnit* InUnit)
{
    if (InUnit && InUnit->GetWorld() != GetWorld())
        return;
    if (ControlledUnit == InUnit) return;
    UnPossess();
    ControlledUnit = InUnit;
    if (ControlledUnit && bWantsMouseCapture) SetMouseCapture(true);
}

void WPlayerController::UnPossess()
{
    SetMouseCapture(false);
    ControlledUnit = nullptr;
    PressedKeys.Empty();
}

void WPlayerController::SetInputWindowId(FWindowId InWindowId)
{
    if (InputWindowId == InWindowId) return;
    SetMouseCapture(false);
    InputWindowId = InWindowId;
    if (ControlledUnit && bWantsMouseCapture) SetMouseCapture(true);
}

void WPlayerController::SetMouseCapture(bool bCapture)
{
    bMouseCaptured = InputWindowId != InvalidWindowId
        && FSurfaceApplication::Get().SetPointerCapture(InputWindowId, bCapture);
    if (bCapture)
        TELOS_LOG(LogCore, Info,
            "[ControllerInputTrace] Capture requested controller={} window={} result={} hasUnit={}",
            GetUniqueID(), InputWindowId, bMouseCaptured, ControlledUnit != nullptr);
}

bool WPlayerController::IsKeyDown(EKey Key) const
{
    return PressedKeys.Contains(Key);
}

void WPlayerController::ProcessInputEvent(const FApplicationEvent& Event)
{
    if (Event.Type == EApplicationEventType::MouseButtonDown)
        TELOS_LOG(LogCore, Info,
            "[ControllerInputTrace] Controller {} received click eventWindow={} inputWindow={} hasUnit={}",
            GetUniqueID(), Event.WindowId, InputWindowId, ControlledUnit != nullptr);
    if (InputWindowId != InvalidWindowId && Event.WindowId != InputWindowId) return;
    if (Event.Type == EApplicationEventType::WindowFocusChanged)
    {
        if (!Event.bFocused)
        {
            PressedKeys.Empty();
            bWantsMouseCapture = false;
            SetMouseCapture(false);
        }
        return;
    }
    if (Event.Type == EApplicationEventType::KeyDown)
    {
        const EKey Key = Event.PhysicalKey != EKey::Unknown ? Event.PhysicalKey : Event.Key;
        if (Key == EKey::Escape)
        {
            bWantsMouseCapture = false;
            SetMouseCapture(false);
            PressedKeys.Empty();
            return;
        }
        if (Key != EKey::Unknown && !Event.bRepeat && !PressedKeys.Contains(Key)) PressedKeys.Add(Key);
    }
    else if (Event.Type == EApplicationEventType::KeyUp)
    {
        const EKey Key = Event.PhysicalKey != EKey::Unknown ? Event.PhysicalKey : Event.Key;
        PressedKeys.Remove(Key);
    }
    else if (Event.Type == EApplicationEventType::MouseButtonDown)
    {
        bWantsMouseCapture = true;
        if (ControlledUnit) SetMouseCapture(true);
    }
    else if (Event.Type == EApplicationEventType::MouseMove && ControlledUnit && bMouseCaptured)
    {
        FRotator3f Rotation = ControlledUnit->GetWorldRotation();
        Rotation.Yaw += Event.DeltaX * LookSensitivity;
        Rotation.Pitch -= Event.DeltaY * LookSensitivity;
        if (Rotation.Pitch > 89.0f) Rotation.Pitch = 89.0f;
        if (Rotation.Pitch < -89.0f) Rotation.Pitch = -89.0f;
        ControlledUnit->SetWorldRotation(Rotation);
    }
}

void WPlayerController::Tick(float DeltaTime)
{
    WObject::Tick(DeltaTime);
    if (!ControlledUnit || MoveSpeed <= 0.0f || DeltaTime <= 0.0f) return;

    const float ForwardInput = (IsKeyDown(EKey::W) ? 1.0f : 0.0f)
        - (IsKeyDown(EKey::S) ? 1.0f : 0.0f);
    const float RightInput = (IsKeyDown(EKey::D) ? 1.0f : 0.0f)
        - (IsKeyDown(EKey::A) ? 1.0f : 0.0f);
    const float UpInput = (IsKeyDown(EKey::E) ? 1.0f : 0.0f)
        - (IsKeyDown(EKey::Q) ? 1.0f : 0.0f);

    const FRotator3f Rotation = ControlledUnit->GetWorldRotation();
    const FVector3f Forward = FVector3f::RotateVector(FVector3f(1.0f, 0.0f, 0.0f), Rotation).GetSafeNormal();
    const FVector3f Right = FVector3f::RotateVector(FVector3f(0.0f, 1.0f, 0.0f), Rotation).GetSafeNormal();
    const FVector3f Up = FVector3f::RotateVector(FVector3f(0.0f, 0.0f, 1.0f), Rotation).GetSafeNormal();

    const FVector3f Direction =
        Forward * ForwardInput + Right * RightInput + Up * UpInput;
    if (Direction.LengthSquared() > 0.0f)
    {
        ControlledUnit->AddWorldOffset(Direction.GetSafeNormal() * (MoveSpeed * DeltaTime));
    }
}
