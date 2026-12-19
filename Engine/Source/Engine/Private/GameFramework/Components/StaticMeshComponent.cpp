#include "GameFramework/Components/StaticMeshComponent.h"

#include "Async/ThreadContext.h"

bool WStaticMeshComponent::SetStaticMesh(const TSharedPtr<FStaticMesh>& InMesh)
{
    FThreadContext::CheckGameThread("bool WStaticMeshComponent::SetStaticMesh");

    if (InMesh.IsValid() && !InMesh->IsValid())
        return false;

    StaticMesh = InMesh;
    if (!StaticMesh.IsValid())
    {
        SetMeshGeometry(TSharedPtr<FVertexBuffer>(), TSharedPtr<FIndexBuffer>(), 0, 0);
        SetBounds(FVector3f::ZeroVector, -1.0f);
        return true;
    }

    SetMeshGeometry(
        StaticMesh->GetVertexBufferOwner(),
        StaticMesh->GetIndexBufferOwner(),
        StaticMesh->GetVertexCount(),
        StaticMesh->GetIndexCount());

    if (StaticMesh->HasBounds())
        SetBounds(StaticMesh->GetBoundsCenter(), StaticMesh->GetBoundsRadius());
    else
        SetBounds(FVector3f::ZeroVector, -1.0f);

    return true;
}

void WStaticMeshComponent::ClearStaticMesh()
{
    FThreadContext::CheckGameThread("void WStaticMeshComponent::ClearStaticMesh");
    SetStaticMesh(TSharedPtr<FStaticMesh>());
}
