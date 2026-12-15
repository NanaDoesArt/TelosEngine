#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerUnit.h"
#include "Application/Application.h"
#include "Application/Window.h"

#include <cmath>\n#include <rtm/quatf.h>

void WPlayerController::Possess(WPlayerUnit* InUnit)
{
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
    FWindow* Window = FApplication::Get().FindWindow(InputWindowId);
    bMouseCaptured = Window && Window->SetRelativeMouseMode(bCapture);
}

bool WPlayerController::IsKeyDown(EKey Key) const
{
    return PressedKeys.Contains(Key);
}

void WPlayerController::ProcessInputEvent(const FApplicationEvent& Event)
{
    if (InputWindowId != InvalidWindowId && Event.WindowId != InputWindowId) return;
    if (Event.Type == EApplicationEventType::WindowFocusChanged)
    {
        if (!Event.bFocused) { PressedKeys.Empty(); SetMouseCapture(false); }
        else if (ControlledUnit && bWantsMouseCapture) SetMouseCapture(true);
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
        FVector3f Rotation = ControlledUnit->GetWorldRotation();
        Rotation.Y += Event.DeltaX * LookSensitivity;
        Rotation.X -= Event.DeltaY * LookSensitivity;
        if (Rotation.X > 89.0f) Rotation.X = 89.0f;
        if (Rotation.X < -89.0f) Rotation.X = -89.0f;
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

    // Keep movement axes identical to the camera's view basis. This makes all
    // movement (including strafing and vertical movement) relative to where
    // the player is looking, rather than mixing camera-relative and world axes.
    constexpr float DegreesToRadians = 0.01745329251994329577f;
    const FVector3f& Rotation = ControlledUnit->GetWorldRotation();
    const rtm::quatf ViewRotation = rtm::quat_normalize(
        rtm::quat_from_euler(
            Rotation.X * DegreesToRadians,
            Rotation.Y * DegreesToRadians,
            Rotation.Z * DegreesToRadians));

    const FVector3f Forward = FVector3f::FromRTM(
        rtm::quat_mul_vector3(rtm::vector_set(1.0f, 0.0f, 0.0f, 0.0f), ViewRotation)).GetSafeNormal();
    const FVector3f Right = FVector3f::FromRTM(
        rtm::quat_mul_vector3(rtm::vector_set(0.0f, 1.0f, 0.0f, 0.0f), ViewRotation)).GetSafeNormal();
    const FVector3f Up = FVector3f::FromRTM(
        rtm::quat_mul_vector3(rtm::vector_set(0.0f, 0.0f, 1.0f, 0.0f), ViewRotation)).GetSafeNormal();

    const FVector3f Direction =
        Forward * ForwardInput + Right * RightInput + Up * UpInput;
    if (Direction.LengthSquared() > 0.0f)
    {
        ControlledUnit->AddWorldOffset(Direction.GetSafeNormal() * (MoveSpeed * DeltaTime));
    }
}
