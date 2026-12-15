#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "Math/Math.h"
#include "Application/InputTypes.h"
#include "WorldObject.generated.h"

class RWorld;
class FApplicationEvent;

RCLASS()
class Engine_API WObject : public RObject
{
    GENERATED()

public:
    virtual RWorld* GetWorld() const;

    virtual void BeginPlay();
    virtual void Tick(float DeltaTime);

    template <typename TComponent>
    TComponent* GetComponent() const
    {
        static_assert(std::is_base_of_v<WComponent, TComponent>,
            "GetComponent<T>() requires a WComponent type.");
        for (RObject* Child : GetChildren())
            if (TComponent* Component = Cast<TComponent>(Child))
                return Component;
        return nullptr;
    }

    template <typename TComponent>
    TComponent* AddComponent()
    {
        static_assert(std::is_base_of_v<WComponent, TComponent>,
            "AddComponent<T>() requires a WComponent type.");
        return NewObject<TComponent>(this);
    }
};

RCLASS()
class Engine_API WComponent : public WObject
{
    GENERATED()

public:
    WObject* GetOwner() const { return GetTypedOuter<WObject>(); }
};

RCLASS()
class Engine_API WPlayerUnit : public WObject
{
    GENERATED()

public:
    void SetWorldLocation(const FVector3f& InLocation) { Location = InLocation; }
    const FVector3f& GetWorldLocation() const { return Location; }
    void AddWorldOffset(const FVector3f& Offset)
    {
        Location.X += Offset.X;
        Location.Y += Offset.Y;
        Location.Z += Offset.Z;
    }

    void SetWorldRotation(const FVector3f& InRotation) { Rotation = InRotation; }
    const FVector3f& GetWorldRotation() const { return Rotation; }

private:
    FVector3f Location = FVector3f::ZeroVector;
    FVector3f Rotation = FVector3f::ZeroVector;
};

RCLASS()
class Engine_API WPlayerController : public WObject
{
    GENERATED()

public:
    void Possess(WPlayerUnit* InUnit) { ControlledUnit = InUnit; }
    void UnPossess() { ControlledUnit = nullptr; }
    WPlayerUnit* GetControlledUnit() const { return ControlledUnit; }

    virtual void ProcessInputEvent(const FApplicationEvent& Event);
    virtual void Tick(float DeltaTime) override;

    void SetMoveSpeed(float InSpeed) { MoveSpeed = InSpeed > 0.0f ? InSpeed : 0.0f; }
    float GetMoveSpeed() const { return MoveSpeed; }
    void SetLookSensitivity(float InSensitivity) { LookSensitivity = InSensitivity; }
    bool IsKeyDown(EKey Key) const;

private:
    WPlayerUnit* ControlledUnit = nullptr;
    TArray<EKey> PressedKeys;
    float MoveSpeed = 5.0f;
    float LookSensitivity = 0.15f;
};
