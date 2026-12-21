#include "GameFramework/Camera.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/WorldObject.h"
#include "GameFramework/PlayerUnit.h"

FVector3f WCameraComponent::GetWorldLocation() const
{
    const WPlayerUnit* Unit = Cast<WPlayerUnit>(GetOwner());
    return Unit
        ? Unit->GetWorldTransform().TransformPosition(RelativeTransform.Translation)
        : RelativeTransform.Translation;
}

FRotator3f WCameraComponent::GetWorldRotation() const
{
    const WPlayerUnit* Unit = Cast<WPlayerUnit>(GetOwner());
    return Unit
        ? FRotator3f::Compose(RelativeTransform.Rotation, Unit->GetWorldRotation())
        : RelativeTransform.Rotation;
}
