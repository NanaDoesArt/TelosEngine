#pragma once
#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Math/Math.h"
#include "PlayerUnit.generated.h"

RCLASS()
class Engine_API WPlayerUnit : public WObject
{
    GENERATED()
public:
    void SetWorldTransform(const FTransform3f& InTransform)
    {
        if (WSceneComponent* Root = GetRootComponent())
            Root->SetWorldTransform(InTransform);
    }
    const FTransform3f& GetWorldTransform() const
    {
        static const FTransform3f Identity;
        const WSceneComponent* Root = GetRootComponent();
        return Root ? Root->GetComponentTransform() : Identity;
    }

    void SetWorldLocation(const FVector3f& InLocation)
    {
        if (WSceneComponent* Root = GetRootComponent())
            Root->SetWorldLocation(InLocation);
    }
    const FVector3f& GetWorldLocation() const { return GetWorldTransform().Translation; }
    void AddWorldOffset(const FVector3f& Offset)
    {
        SetWorldLocation(GetWorldLocation() + Offset);
    }

    void SetWorldRotation(const FRotator3f& InRotation)
    {
        if (WSceneComponent* Root = GetRootComponent())
            Root->SetWorldRotation(InRotation);
    }
    const FRotator3f& GetWorldRotation() const { return GetWorldTransform().Rotation; }
};
