#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "Math/Math.h"
#include "PlayerUnit.generated.h"

RCLASS()
class Engine_API WPlayerUnit : public WObject
{
    GENERATED()
public:
    void SetWorldTransform(const FTransform3f& InTransform) { Transform = InTransform; }
    const FTransform3f& GetWorldTransform() const { return Transform; }

    void SetWorldLocation(const FVector3f& InLocation) { Transform.Translation = InLocation; }
    const FVector3f& GetWorldLocation() const { return Transform.Translation; }
    void AddWorldOffset(const FVector3f& Offset) { Transform.Translation += Offset; }

    void SetWorldRotation(const FVector3f& InRotation) { Transform.RotationDegrees = InRotation; }
    const FVector3f& GetWorldRotation() const { return Transform.RotationDegrees; }

private:
    FTransform3f Transform;
};
