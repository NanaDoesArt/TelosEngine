#include "GameFramework/Components/MeshComponent.h"

#include "Async/ThreadContext.h"

void WMeshComponent::SetMaterial(RMaterialInterface* InMaterial)
{
    FThreadContext::CheckGameThread("void WMeshComponent::SetMaterial");

    if (Material.Get() == InMaterial)
        return;

    Material = InMaterial;
    MarkRenderStateDirty();
}
