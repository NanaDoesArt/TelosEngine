#include "GameFramework/Camera.h"
#include "GameFramework/Components/CameraComponent.h"
""#include "GameFramework/World.h"

WCameraComponent::WCameraComponent()
{
    SetRelativeLocation(FVector3f(0.0f, 0.0f, 1.6f));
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
""