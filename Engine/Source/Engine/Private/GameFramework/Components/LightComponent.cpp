#include "GameFramework/Components/LightComponent.h"

#include "Async/ThreadContext.h"
#include "GameFramework/PlayerUnit.h"
#include "GameFramework/World.h"

#include <algorithm>
#include <cmath>

void WLightComponent::SetEnabled(bool bInEnabled)
{
    FThreadContext::CheckGameThread("WLightComponent::SetEnabled");
    if (bEnabled == bInEnabled)
        return;
    bEnabled = bInEnabled;
    MarkLightStateDirty();
}

void WLightComponent::SetColor(const FVector3f& InColor)
{
    FThreadContext::CheckGameThread("WLightComponent::SetColor");
    Color = FVector3f(
        std::max(0.0f, InColor.X),
        std::max(0.0f, InColor.Y),
        std::max(0.0f, InColor.Z));
    MarkLightStateDirty();
}

void WLightComponent::SetIntensity(float InIntensity)
{
    FThreadContext::CheckGameThread("WLightComponent::SetIntensity");
    Intensity = std::isfinite(InIntensity) ? std::max(0.0f, InIntensity) : 0.0f;
    MarkLightStateDirty();
}

void WLightComponent::SetRelativeTransform(const FTransform3f& InTransform)
{
    FThreadContext::CheckGameThread("WLightComponent::SetRelativeTransform");
    RelativeTransform = InTransform;
    MarkLightStateDirty();
}

void WLightComponent::SetRelativeLocation(const FVector3f& InLocation)
{
    FThreadContext::CheckGameThread("WLightComponent::SetRelativeLocation");
    RelativeTransform.Translation = InLocation;
    MarkLightStateDirty();
}

void WLightComponent::SetRelativeRotation(const FRotator3f& InRotation)
{
    FThreadContext::CheckGameThread("WLightComponent::SetRelativeRotation");
    RelativeTransform.Rotation = InRotation;
    MarkLightStateDirty();
}

FVector3f WLightComponent::GetWorldLocation() const
{
    const WPlayerUnit* Unit = Cast<WPlayerUnit>(GetOwner());
    return Unit
        ? Unit->GetWorldTransform().TransformPosition(RelativeTransform.Translation)
        : RelativeTransform.Translation;
}

FRotator3f WLightComponent::GetWorldRotation() const
{
    const WPlayerUnit* Unit = Cast<WPlayerUnit>(GetOwner());
    return Unit
        ? FRotator3f::Compose(RelativeTransform.Rotation, Unit->GetWorldRotation())
        : RelativeTransform.Rotation;
}

FLightComponentRenderData WLightComponent::GetRenderData() const
{
    FLightComponentRenderData Data;
    Data.Type = GetLightType();
    Data.Position = GetWorldLocation();
    Data.Direction = FVector3f::RotateVector(
        FVector3f(1.0f, 0.0f, 0.0f), GetWorldRotation()).GetSafeNormal();
    Data.Color = Color;
    Data.Intensity = Intensity;
    Data.Radius = GetLightRadius();
    Data.bEnabled = bEnabled;
    return Data;
}

void WLightComponent::OnRegister()
{
    FThreadContext::CheckGameThread("WLightComponent::OnRegister");
    if (RWorld* World = GetRegisteredWorld())
        World->RegisterLightComponent(*this);
}

void WLightComponent::OnUnregister()
{
    FThreadContext::CheckGameThread("WLightComponent::OnUnregister");
    if (RWorld* World = GetRegisteredWorld())
        World->UnregisterLightComponent(GetUniqueID());
}

void WLightComponent::MarkLightStateDirty()
{
    FThreadContext::CheckGameThread("WLightComponent::MarkLightStateDirty");
    if (RWorld* World = GetRegisteredWorld())
        World->UpdateLightComponent(*this);
}

void WPointLightComponent::SetRadius(float InRadius)
{
    FThreadContext::CheckGameThread("WPointLightComponent::SetRadius");
    Radius = std::isfinite(InRadius) ? std::max(0.001f, InRadius) : 0.001f;
    MarkLightStateDirty();
}
