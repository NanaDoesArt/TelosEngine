#include "RenderTestScene.h"

#include "Application/SurfaceApplication.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/Components/LightComponent.h"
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

    WObject* DirectionalLightObject = World.SpawnObject<WObject>();
    WObject* PointLightObject = World.SpawnObject<WObject>();
    if (!DirectionalLightObject || !PointLightObject)
        return false;

    WDirectionalLightComponent* DirectionalLight =
        NewObject<WDirectionalLightComponent>(DirectionalLightObject);
    WPointLightComponent* PointLight =
        NewObject<WPointLightComponent>(PointLightObject);
    if (!DirectionalLight || !PointLight)
        return false;

    // Rays travel forward and down, so the light vector points upward
    // toward the grid's +Z-facing surfaces.
    DirectionalLight->SetRelativeRotation(FRotator3f(-35.0f, 0.0f, 0.0f));
    DirectionalLight->SetColor(FVector3f(1.0f, 0.88f, 0.72f));
    DirectionalLight->SetIntensity(1.6f);

    PointLight->SetRelativeLocation(FVector3f(7.0f, -1.6f, 2.5f));
    PointLight->SetColor(FVector3f(0.35f, 0.62f, 1.0f));
    PointLight->SetIntensity(3.0f);
    PointLight->SetRadius(9.0f);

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
