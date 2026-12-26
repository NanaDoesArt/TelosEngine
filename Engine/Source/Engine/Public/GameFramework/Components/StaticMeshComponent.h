#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/MeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/PrimitiveMeshLibrary.h"
#include "Templates/SharedObjectPtr.h"

#include "StaticMeshComponent.generated.h"

// Renders a shared RStaticMesh asset (the engine equivalent of
// UStaticMeshComponent). Geometry ownership and bounds come from the mesh; the
// component keeps the shader/pipeline state used by the scene renderer.
RCLASS()
class Engine_API WStaticMeshComponent : public WMeshComponent
{
    GENERATED()

public:
    bool SetStaticMesh(RStaticMesh* InMesh);
    void Serialize(FArchive& Ar) override;
    void ClearStaticMesh();

    RStaticMesh* GetStaticMesh() const { return StaticMesh.Get(); }

protected:
    void OnRegister() override;
    bool HasAssetBackedGeometrySource() const override
    {
        return bUsesPrimitiveMeshLibrary || !StaticMeshAsset.IsNull();
    }

private:
    bool RefreshStaticMeshResources();

    RPROPERTY()
    FAssetReference StaticMeshAsset;
    bool bUsesPrimitiveMeshLibrary = false;
    EPrimitiveMeshType PrimitiveMeshType = EPrimitiveMeshType::Cube;
    TSharedObjectPtr<RStaticMesh> StaticMesh;
};
