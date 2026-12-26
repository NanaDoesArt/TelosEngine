#include "GameFramework/Components/StaticMeshComponent.h"

#include "Async/ThreadContext.h"
#include "Engine/Engine.h"
#include "Serialization.h"

bool WStaticMeshComponent::SetStaticMesh(RStaticMesh* InMesh)
{
    FThreadContext::CheckGameThread("bool WStaticMeshComponent::SetStaticMesh");

    if (StaticMesh.Get() != InMesh)
        StaticMesh = InMesh;

    bUsesPrimitiveMeshLibrary = false;
    StaticMeshAsset.SetPath(FString());
    if (InMesh)
    {
        if (REngine* Engine = GetTypedOuter<REngine>())
            bUsesPrimitiveMeshLibrary =
                Engine->GetPrimitiveMeshes().FindType(InMesh, PrimitiveMeshType);

        if (!bUsesPrimitiveMeshLibrary)
            StaticMeshAsset.SetPath(InMesh->GetAssetPath());
    }

    return RefreshStaticMeshResources();
}

void WStaticMeshComponent::Serialize(FArchive& Ar)
{
    // Prepare the reflected asset reference before the base component serializer
    // reaches RObject, which writes properties for the complete dynamic class chain.
    if (Ar.IsSaving())
    {
        if (RStaticMesh* CurrentMesh = StaticMesh.Get())
        {
            EPrimitiveMeshType BuiltInType = EPrimitiveMeshType::Cube;
            REngine* Engine = GetTypedOuter<REngine>();
            bUsesPrimitiveMeshLibrary = Engine &&
                Engine->GetPrimitiveMeshes().FindType(CurrentMesh, BuiltInType);

            if (bUsesPrimitiveMeshLibrary)
            {
                PrimitiveMeshType = BuiltInType;
                StaticMeshAsset.SetPath(FString());
            }
            else if (CurrentMesh->HasAssetPath())
            {
                StaticMeshAsset.SetPath(CurrentMesh->GetAssetPath());
            }
            else
            {
                Ar.SetError();
                return;
            }
        }
        else
        {
            // Unresolved asset references remain valid authored state.
            bUsesPrimitiveMeshLibrary = false;
        }
    }

    WMeshComponent::Serialize(Ar);
    Ar << bUsesPrimitiveMeshLibrary;
    Ar << PrimitiveMeshType;

    if (Ar.IsLoading())
    {
        const uint8_t TypeValue = static_cast<uint8_t>(PrimitiveMeshType);
        if (TypeValue > static_cast<uint8_t>(EPrimitiveMeshType::Capsule) ||
            (bUsesPrimitiveMeshLibrary && !StaticMeshAsset.IsNull()))
            Ar.SetError();
        StaticMesh.Reset();
    }
}

bool WStaticMeshComponent::RefreshStaticMeshResources()
{
    FThreadContext::CheckGameThread("bool WStaticMeshComponent::RefreshStaticMeshResources");

    if (!StaticMesh.Get() && bUsesPrimitiveMeshLibrary)
    {
        if (REngine* Engine = GetTypedOuter<REngine>())
            StaticMesh = Engine->GetPrimitiveMeshes().Get(PrimitiveMeshType);
    }

    if (!StaticMesh.Get() && !StaticMeshAsset.IsNull())
    {
        FString LoadError;
        StaticMesh = StaticMeshAsset.Load<RStaticMesh>(&LoadError);
        if (!StaticMesh.Get())
        {
            TELOS_LOG(LogCore, Warning,
                "[StaticMesh] Could not load assigned mesh '{}': {}",
                StaticMeshAsset.GetPath().CStr(), LoadError.CStr());
        }
    }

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
