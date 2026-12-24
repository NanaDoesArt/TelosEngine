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
    if (!Mesh)
    {
        SetMeshGeometry(
            TSharedPtr<FVertexBuffer>(),
            TSharedPtr<FIndexBuffer>(),
            0, 0);
        SetBounds(FVector3f::ZeroVector, -1.0f);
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
            SetMeshGeometry(
                TSharedPtr<FVertexBuffer>(),
                TSharedPtr<FIndexBuffer>(),
                0, 0);
            SetBounds(FVector3f::ZeroVector, -1.0f);
            return false;
        }
    }
    else if (!Mesh->IsValid())
    {
        // A component may be configured before it is attached to an Engine.
        // Its asset reference is retained and resolved again during OnRegister.
        SetMeshGeometry(
            TSharedPtr<FVertexBuffer>(),
            TSharedPtr<FIndexBuffer>(),
            0, 0);
        SetBounds(FVector3f::ZeroVector, -1.0f);
        return true;
    }

    if (!Mesh->IsValid())
    {
        SetMeshGeometry(
            TSharedPtr<FVertexBuffer>(),
            TSharedPtr<FIndexBuffer>(),
            0, 0);
        SetBounds(FVector3f::ZeroVector, -1.0f);
        return false;
    }

    SetMeshGeometry(
        Mesh->GetVertexBufferOwner(),
        Mesh->GetIndexBufferOwner(),
        Mesh->GetVertexCount(),
        Mesh->GetIndexCount());

    if (Mesh->HasBounds())
        SetBounds(Mesh->GetBoundsCenter(), Mesh->GetBoundsRadius());
    else
        SetBounds(FVector3f::ZeroVector, -1.0f);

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
