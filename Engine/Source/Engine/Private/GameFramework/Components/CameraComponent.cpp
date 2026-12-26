#include "GameFramework/Camera.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/World.h"

WCameraComponent::WCameraComponent()
    : WSceneComponent(FTransform3f{
        FVector3f(0.0f, 0.0f, 1.6f),
        FRotator3f::ZeroRotator(),
        FVector3f(1.0f, 1.0f, 1.0f)
    })
{
}

void WCameraComponent::OnRegister()
{
    if (RWorld* World = GetRegisteredWorld())
        World->RegisterCameraComponent(*this);
}

void WCameraComponent::OnUnregister()
{
    if (RWorld* World = GetRegisteredWorld())
        World->UnregisterCameraComponent(GetUniqueID());
}
