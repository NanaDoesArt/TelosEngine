#include "GameFramework/Components/MeshComponent.h"

#include "Async/ThreadContext.h"
#include "Engine/Engine.h"
#include "Materials/MaterialResolver.h"

void WMeshComponent::SetMaterial(RMaterialInterface* InMaterial)
{
    FThreadContext::CheckGameThread("void WMeshComponent::SetMaterial");

    if (Material.Get() == InMaterial)
        return;

    Material = InMaterial;
    RefreshMaterialShaderSource();
}

void WMeshComponent::RefreshMaterialShaderSource()
{
    FThreadContext::CheckGameThread("void WMeshComponent::RefreshMaterialShaderSource");

    TSharedPtr<const FMaterial> ResolvedMaterial;
    REngine* Engine = GetTypedOuter<REngine>();
    FString Error;
    if (!FMaterialResolver::Resolve(Material.Get(), Engine, ResolvedMaterial, &Error))
    {
        TELOS_LOG(LogCore, Warning,
            "[Materials] Could not resolve assigned material: {}",
            Error.CStr());
    }

    SetResolvedMaterial(eastl::move(ResolvedMaterial));
}

void WMeshComponent::OnRegister()
{
    FThreadContext::CheckGameThread("void WMeshComponent::OnRegister");
    // Reflected properties may have been restored from an asset before the
    // component enters a World, so resolve the material before registration
    // captures the initial primitive snapshot.
    RefreshMaterialShaderSource();
    Super::OnRegister();
}
