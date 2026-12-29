#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/PrimitiveComponent.h"
#include "Materials/MaterialInterface.h"
#include "Templates/SharedObjectPtr.h"

#include "MeshComponent.generated.h"

// Base for components that present a mesh through the primitive pipeline
// (the engine equivalent of UMeshComponent). Concrete subclasses supply the
// mesh asset and material state.
RCLASS(Abstract)
class Engine_API WMeshComponent : public WPrimitiveComponent
{
    GENERATED()

public:
    WMeshComponent() = default;
    void Serialize(FArchive& Ar) override;

    // Assigns the material used by this mesh component. The shared object handle
    // pins the asset for as long as the component references it, including while
    // renderer snapshots are being refreshed from the game thread.
    void SetMaterial(RMaterialInterface* InMaterial);
    RMaterialInterface* GetMaterial() const { return Material.Get(); }

protected:
    void OnRegister() override;

private:
    void RefreshMaterialShaderSource();
    RPROPERTY()
    FAssetReference MaterialAsset;
    TSharedObjectPtr<RMaterialInterface> Material;
};
