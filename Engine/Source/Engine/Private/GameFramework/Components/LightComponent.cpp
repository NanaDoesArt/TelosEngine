#include "GameFramework/Components/LightComponent.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "Serialization.h"

#include <algorithm>
#include <cmath>

void WLightComponent::Serialize(FArchive& Ar)
{
    WSceneComponent::Serialize(Ar);
    Ar << Color.X;
    Ar << Color.Y;
    Ar << Color.Z;
    Ar << Intensity;
    Ar << bEnabled;
}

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

void WLightComponent::OnTransformUpdated()
{
    MarkLightStateDirty();
}

void WLightComponent::MarkLightStateDirty()
{
    FThreadContext::CheckGameThread("WLightComponent::MarkLightStateDirty");
    if (RWorld* World = GetRegisteredWorld())
        World->UpdateLightComponent(*this);
}

void WPointLightComponent::Serialize(FArchive& Ar)
{
    WLightComponent::Serialize(Ar);
    Ar << Radius;
}

void WPointLightComponent::SetRadius(float InRadius)
{
    FThreadContext::CheckGameThread("WPointLightComponent::SetRadius");
    Radius = std::isfinite(InRadius) ? std::max(0.001f, InRadius) : 0.001f;
    MarkLightStateDirty();
}
