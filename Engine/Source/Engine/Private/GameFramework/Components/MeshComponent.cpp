#include "GameFramework/Components/MeshComponent.h"

#include "Async/ThreadContext.h"
#include "Engine/Engine.h"
#include "Materials/MaterialResolver.h"
#include "Serialization.h"

void WMeshComponent::SetMaterial(RMaterialInterface* InMaterial)
{
    FThreadContext::CheckGameThread("void WMeshComponent::SetMaterial");

    if (Material.Get() == InMaterial)
        return;

    Material = InMaterial;
    MaterialAsset.SetPath(InMaterial ? InMaterial->GetAssetPath() : FString());
    RefreshMaterialShaderSource();
}

void WMeshComponent::Serialize(FArchive& Ar)
{
    // Update the reflected path before WSceneComponent reaches RObject::Serialize,
    // which writes this component's reflected properties for the complete class chain.
    if (Ar.IsSaving())
    {
        if (RMaterialInterface* CurrentMaterial = Material.Get())
        {
            if (!CurrentMaterial->HasAssetPath())
            {
                Ar.SetError();
                return;
            }
            MaterialAsset.SetPath(CurrentMaterial->GetAssetPath());
        }
    }

    SerializePrimitiveState(Ar, true);
    if (Ar.IsLoading())
        Material.Reset();
}

void WMeshComponent::RefreshMaterialShaderSource()
{
    FThreadContext::CheckGameThread("void WMeshComponent::RefreshMaterialShaderSource");

    if (!Material.Get() && !MaterialAsset.IsNull())
    {
        FString LoadError;
        Material = MaterialAsset.Load<RMaterialInterface>(&LoadError);
        if (!Material.Get())
        {
            TELOS_LOG(LogCore, Warning,
                "[Materials] Could not load assigned material '{}': {}",
                MaterialAsset.GetPath().CStr(), LoadError.CStr());
        }
    }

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
