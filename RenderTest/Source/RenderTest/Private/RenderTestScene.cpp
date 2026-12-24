#include "RenderTestScene.h"

#include "Application/SurfaceApplication.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerUnit.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/World.h"
#include "Logging/Log.h"
#include "Object/Object.h"
#include "Window/SurfaceWindow.h"

bool CreateRenderTestScene(
    RWorld& World,
    RStaticMesh& ReferenceMesh,
    RMaterialInterface& VertexColorMaterial,
    bool bCreateReferenceTriangle)
{
    WPlayerUnit* PlayerUnit = World.SpawnObject<WPlayerUnit>();
    if (!PlayerUnit)
        return false;

    WCameraComponent* Camera = NewObject<WCameraComponent>(PlayerUnit);
    WPlayerController* PlayerController = World.SpawnObject<WPlayerController>();
    if (!Camera || !PlayerController)
        return false;

    PlayerController->Possess(PlayerUnit);

    const TArray<TSharedRef<SurfaceWindow>>& Windows =
        FSurfaceApplication::Get().GetWindows();
    if (Windows.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Cannot bind the free-fly controller: no Surface window exists.");
        return false;
    }
    PlayerController->SetInputWindowId(Windows[0]->GetWindowId());

    if (!bCreateReferenceTriangle)
        return true;

    WObject* TriangleObject = World.SpawnObject<WObject>();
    if (!TriangleObject)
        return false;

    WStaticMeshComponent* MeshComponent =
        NewObject<WStaticMeshComponent>(TriangleObject);
    if (!MeshComponent)
    {
        Destroy(TriangleObject);
        return false;
    }

    if (!MeshComponent->SetViewProjectionUniformName("u_viewProjection")
        || !MeshComponent->SetStaticMesh(&ReferenceMesh))
    {
        Destroy(TriangleObject);
        return false;
    }

    MeshComponent->SetMaterial(&VertexColorMaterial);
    return true;
}
