#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/MeshComponent.h"
#include "GameFramework/StaticMesh.h"

#include "StaticMeshComponent.generated.h"

// Renders a shared FStaticMesh asset (the engine equivalent of
// UStaticMeshComponent). Geometry ownership and bounds come from the mesh; the
// component keeps the shader/pipeline state used by the scene renderer.
RCLASS()
class Engine_API WStaticMeshComponent : public WMeshComponent
{
    GENERATED()

public:
    bool SetStaticMesh(const TSharedPtr<FStaticMesh>& InMesh);
    void ClearStaticMesh();

    const TSharedPtr<FStaticMesh>& GetStaticMesh() const { return StaticMesh; }

private:
    TSharedPtr<FStaticMesh> StaticMesh;
};
