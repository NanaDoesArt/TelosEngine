#include "GameFramework/WorldObject.h"
#include "GameFramework/World.h"
#include "Application/ApplicationEvent.h"

#include <cmath>

RWorld* WObject::GetWorld() const
{
    return GetTypedOuter<RWorld>();
}

void WObject::BeginPlay()
{
    TArray<uint64_t> ChildIDs;
    for (RObject* Child : GetChildren())
        ChildIDs.Add(Child->GetUniqueID());

    for (uint64_t ChildID : ChildIDs)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildID)))
            Child->BeginPlay();
}

void WObject::Tick(float DeltaTime)
{
    TArray<uint64_t> ChildIDs;
    for (RObject* Child : GetChildren())
        ChildIDs.Add(Child->GetUniqueID());

    for (uint64_t ChildID : ChildIDs)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildID)))
            Child->Tick(DeltaTime);
}

bool WPlayerController::IsKeyDown(EKey Key) const
{
    return PressedKeys.Contains(Key);
}

void WPlayerController::ProcessInputEvent(const FApplicationEvent& Event)
{
    if (Event.Type == EApplicationEventType::KeyDown)
    {
        const EKey Key = Event.PhysicalKey != EKey::Unknown ? Event.PhysicalKey : Event.Key;
        if (Key != EKey::Unknown && !PressedKeys.Contains(Key))
            PressedKeys.Add(Key);
    }
    else if (Event.Type == EApplicationEventType::KeyUp)
    {
        const EKey Key = Event.PhysicalKey != EKey::Unknown ? Event.PhysicalKey : Event.Key;
        PressedKeys.Remove(Key);
    }
    else if (Event.Type == EApplicationEventType::WindowFocusChanged && !Event.bFocused)
    {
        PressedKeys.Empty();
    }
    else if (Event.Type == EApplicationEventType::MouseMove && ControlledUnit)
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
    if (!ControlledUnit || MoveSpeed <= 0.0f || DeltaTime <= 0.0f)
        return;

    const float Forward = (IsKeyDown(EKey::W) ? 1.0f : 0.0f)
        - (IsKeyDown(EKey::S) ? 1.0f : 0.0f);
    const float Right = (IsKeyDown(EKey::D) ? 1.0f : 0.0f)
        - (IsKeyDown(EKey::A) ? 1.0f : 0.0f);
    const float Up = (IsKeyDown(EKey::E) ? 1.0f : 0.0f)
        - (IsKeyDown(EKey::Q) ? 1.0f : 0.0f);

    const FVector3f& Rotation = ControlledUnit->GetWorldRotation();
    constexpr float DegreesToRadians = 0.01745329251994329577f;
    const float Yaw = Rotation.Y * DegreesToRadians;
    const float Pitch = Rotation.X * DegreesToRadians;
    FVector3f Direction(
        Forward * std::cos(Yaw) * std::cos(Pitch) - Right * std::sin(Yaw),
        Forward * std::sin(Yaw) * std::cos(Pitch) + Right * std::cos(Yaw),
        Up - Forward * std::sin(Pitch));
    Direction = Direction.GetSafeNormal();
    ControlledUnit->AddWorldOffset(Direction * (MoveSpeed * DeltaTime));
}
