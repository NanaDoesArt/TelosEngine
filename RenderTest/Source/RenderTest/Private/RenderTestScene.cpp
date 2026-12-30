#include "RenderTestScene.h"

#include "Application/SurfaceApplication.h"
#include "GameFramework/Components/CameraComponent.h"
#include "GameFramework/Components/LightComponent.h"
#include "GameFramework/Components/StaticMeshComponent.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/Player.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerUnit.h"
#include "Engine/StaticMesh.h"
#include "Engine/Engine.h"
#include "Engine/PrimitiveMeshLibrary.h"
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

    WCameraComponent* Camera = PlayerUnit->CreateComponent<WCameraComponent>();
    RGameInstance* GameInstance = World.GetGameInstance();
    if (!Camera || !GameInstance)
        return false;

    RPlayer* Player = GameInstance->GetPlayers().IsEmpty()
        ? GameInstance->CreatePlayer()
        : GameInstance->GetPlayers()[0];
    WPlayerController* PlayerController =
        Player ? Player->InitializePlayerController(&World) : nullptr;
    if (!PlayerController)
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
        DirectionalLightObject->CreateComponent<WDirectionalLightComponent>();
    WPointLightComponent* PointLight =
        PointLightObject->CreateComponent<WPointLightComponent>();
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
        TriangleObject->CreateComponent<WStaticMeshComponent>();
    if (!MeshComponent)
    {
        Destroy(TriangleObject);
        return false;
    }

    if (!MeshComponent->SetStaticMesh(&ReferenceMesh))
    {
        Destroy(TriangleObject);
        return false;
    }

    MeshComponent->SetMaterial(&VertexColorMaterial);
    return true;
}


namespace
{
    bool CreateLightingCubeFreeFlyCamera(RWorld& World)
    {
        WPlayerUnit* PlayerUnit = World.SpawnObject<WPlayerUnit>();
        if (!PlayerUnit)
            return false;

        // Raise the eye point and tilt down slightly so the ground receiver and
        // the projected shadow remain in the inspection camera's composition.
        PlayerUnit->SetWorldLocation(FVector3f(0.0f, 0.0f, 1.2f));
        PlayerUnit->SetWorldRotation(FRotator3f(-13.0f, 0.0f, 0.0f));

        WCameraComponent* Camera = PlayerUnit->CreateComponent<WCameraComponent>();
        RGameInstance* GameInstance = World.GetGameInstance();
        if (!Camera || !GameInstance)
            return false;

        RPlayer* Player = GameInstance->GetPlayers().IsEmpty()
            ? GameInstance->CreatePlayer()
            : GameInstance->GetPlayers()[0];
        WPlayerController* PlayerController =
            Player ? Player->InitializePlayerController(&World) : nullptr;
        if (!Camera || !PlayerController)
            return false;

        PlayerController->Possess(PlayerUnit);

        const TArray<TSharedRef<SurfaceWindow>>& Windows =
            FSurfaceApplication::Get().GetWindows();
        if (Windows.IsEmpty())
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/LightingCube] Cannot bind the free-fly controller: no Surface window exists.");
            return false;
        }

        PlayerController->SetInputWindowId(Windows[0]->GetWindowId());
        return true;
    }


}

bool CreateRenderTestLightingCubeScene(
    RWorld& World,
    RMaterialInterface& LightingMaterial)
{
    if (!CreateLightingCubeFreeFlyCamera(World))
        return false;

    WObject* DirectionalLightObject = World.SpawnObject<WObject>();
    WObject* PointLightObject = World.SpawnObject<WObject>();
    if (!DirectionalLightObject || !PointLightObject)
        return false;

    WDirectionalLightComponent* DirectionalLight =
        DirectionalLightObject->CreateComponent<WDirectionalLightComponent>();
    WPointLightComponent* PointLight =
        PointLightObject->CreateComponent<WPointLightComponent>();
    if (!DirectionalLight || !PointLight)
        return false;

    const FRotator3f DirectionalLightRotation(-35.0f, 0.0f, 0.0f);
    DirectionalLight->SetRelativeRotation(DirectionalLightRotation);
    DirectionalLight->SetColor(FVector3f(1.0f, 0.91f, 0.78f));
    DirectionalLight->SetIntensity(0.95f);

    PointLight->SetRelativeLocation(FVector3f(3.5f, -2.4f, 3.1f));
    PointLight->SetColor(FVector3f(0.28f, 0.52f, 1.0f));
    PointLight->SetIntensity(2.2f);
    PointLight->SetRadius(7.5f);

    REngine* Engine = World.GetTypedOuter<REngine>();
    if (!Engine)
        return false;

    FPrimitiveMeshLibrary& PrimitiveMeshes = Engine->GetPrimitiveMeshes();
    RStaticMesh* FloorMesh = PrimitiveMeshes.Plane();
    RStaticMesh* CubeMesh = PrimitiveMeshes.Cube();

    FTransform3f CubeTransform;
    CubeTransform.Translation = FVector3f(5.8f, 0.0f, 1.6f);
    CubeTransform.Rotation = FRotator3f(18.0f, 32.0f, 0.0f);
    CubeTransform.Scale = FVector3f(1.0f, 1.0f, 1.0f);

    if (!FloorMesh || !CubeMesh)
        return false;

    WObject* FloorObject = World.SpawnObject<WObject>();
    WObject* CubeObject = World.SpawnObject<WObject>();
    if (!FloorObject || !CubeObject)
    {
        if (FloorObject) Destroy(FloorObject);
        if (CubeObject) Destroy(CubeObject);
        return false;
    }

    WStaticMeshComponent* FloorComponent =
        FloorObject->CreateComponent<WStaticMeshComponent>();
    WStaticMeshComponent* CubeComponent =
        CubeObject->CreateComponent<WStaticMeshComponent>();
    if (!FloorComponent || !CubeComponent
        || !FloorComponent->SetStaticMesh(FloorMesh)
        || !CubeComponent->SetStaticMesh(CubeMesh))
    {
        Destroy(FloorObject);
        Destroy(CubeObject);
        return false;
    }

    FloorComponent->SetRelativeLocation(FVector3f(7.0f, 0.0f, 0.0f));
    FloorComponent->SetRelativeScale(FVector3f(10.0f, 9.0f, 1.0f));
    FloorComponent->SetMaterial(&LightingMaterial);
    CubeComponent->SetWorldTransform(CubeTransform);
    CubeComponent->SetMaterial(&LightingMaterial);

    TELOS_LOG(LogCore, Info,
        "[RenderTest/LightingCube] Created isolated lit-cube scene with a ground receiver and renderer-generated directional shadows.");
    return true;
}
