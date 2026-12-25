#include "GameFramework/Components/StaticMeshComponent.h"

#include "Async/ThreadContext.h"
#include "Engine/Engine.h"

bool WStaticMeshComponent::SetStaticMesh(RStaticMesh* InMesh)
{
    FThreadContext::CheckGameThread("bool WStaticMeshComponent::SetStaticMesh");

    if (StaticMesh.Get() != InMesh)
        StaticMesh = InMesh;

    return RefreshStaticMeshResources();
}

bool WStaticMeshComponent::RefreshStaticMeshResources()
{
    FThreadContext::CheckGameThread("bool WStaticMeshComponent::RefreshStaticMeshResources");

    RStaticMesh* Mesh = StaticMesh.Get();
    const auto SetEmptyMesh = [this]()
    {
        SetMeshGeometryAndBounds(
            TSharedPtr<FVertexBuffer>(),
            TSharedPtr<FIndexBuffer>(),
            0, 0, FVector3f::ZeroVector, -1.0f);
    };

    if (!Mesh)
    {
        SetEmptyMesh();
        return true;
    }

    REngine* Engine = GetTypedOuter<REngine>();
    if (Engine)
    {
        if (!Engine->InitializeStaticMeshAssetResource(*Mesh))
        {
            TELOS_LOG(LogCore, Warning,
                "[StaticMesh] Could not initialize GPU resources for '{}'.",
                Mesh->GetAssetPath().CStr());
            SetEmptyMesh();
            return false;
        }
    }
    else if (!Mesh->IsValid())
    {
        // A component may be configured before it is attached to an Engine.
        // Its asset reference is retained and resolved again during OnRegister.
        SetEmptyMesh();
        return true;
    }

    if (!Mesh->IsValid())
    {
        SetEmptyMesh();
        return false;
    }

    const FVector3f BoundsCenter = Mesh->HasBounds()
        ? Mesh->GetBoundsCenter() : FVector3f::ZeroVector;
    const float BoundsRadius = Mesh->HasBounds()
        ? Mesh->GetBoundsRadius() : -1.0f;
    SetMeshGeometryAndBounds(
        Mesh->GetVertexBufferOwner(),
        Mesh->GetIndexBufferOwner(),
        Mesh->GetRenderVertexCount(),
        Mesh->GetIndexCount(),
        BoundsCenter,
        BoundsRadius,
        Mesh->GetIndirectArgumentsOwner(),
        Mesh->GetIndirectDrawCount(),
        Mesh->GetTileBoundsOwner(),
        Mesh->GetTileCommandSourceOwner(),
        Mesh->GetTileVisibilityProgram());
    return true;
}
void WStaticMeshComponent::ClearStaticMesh()
{
    FThreadContext::CheckGameThread("void WStaticMeshComponent::ClearStaticMesh");
    SetStaticMesh(nullptr);
}

void WStaticMeshComponent::OnRegister()
{
    FThreadContext::CheckGameThread("void WStaticMeshComponent::OnRegister");
    if (!RefreshStaticMeshResources())
    {
        TELOS_LOG(LogCore, Warning,
            "[StaticMesh] Could not restore the assigned static mesh during component registration.");
    }
    Super::OnRegister();
}
