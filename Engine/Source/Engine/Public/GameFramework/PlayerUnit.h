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
    void SetWorldLocation(const FVector3f& InLocation) { Location = InLocation; }
    const FVector3f& GetWorldLocation() const { return Location; }
    void AddWorldOffset(const FVector3f& Offset) { Location += Offset; }
    void SetWorldRotation(const FVector3f& InRotation) { Rotation = InRotation; }
    const FVector3f& GetWorldRotation() const { return Rotation; }
private:
    FVector3f Location = FVector3f::ZeroVector;
    FVector3f Rotation = FVector3f::ZeroVector;
};
