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
#include "RHI/Primitives.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <vector>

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


namespace
{
    struct FLightingCubeVertex
    {
        float Position[3];
        float Normal[3];
        float UV0[2];
        float UV1[2];
        uint8_t Color[4];
    };

    bool CreateLightingCubeFreeFlyCamera(RWorld& World)
    {
        WPlayerUnit* PlayerUnit = World.SpawnObject<WPlayerUnit>();
        if (!PlayerUnit)
            return false;

        // Raise the eye point and tilt down slightly so the ground receiver and
        // the projected shadow remain in the inspection camera's composition.
        PlayerUnit->SetWorldLocation(FVector3f(0.0f, 0.0f, 1.2f));
        PlayerUnit->SetWorldRotation(FRotator3f(-13.0f, 0.0f, 0.0f));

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
                "[RenderTest/LightingCube] Cannot bind the free-fly controller: no Surface window exists.");
            return false;
        }

        PlayerController->SetInputWindowId(Windows[0]->GetWindowId());
        return true;
    }

    RStaticMesh* CreateLightingCubeMesh(RWorld& World)
    {
        RStaticMesh* Mesh = NewObject<RStaticMesh>(&World);
        if (!Mesh)
            return nullptr;

        TArray<FLightingCubeVertex> Vertices;
        Vertices.Reserve(24);
        TArray<uint16_t> Indices;
        Indices.Reserve(36);

        const auto AddVertex = [&Vertices](
            const FVector3f& Position,
            const FVector3f& Normal,
            float U,
            float V)
        {
            FLightingCubeVertex Vertex{};
            Vertex.Position[0] = Position.X;
            Vertex.Position[1] = Position.Y;
            Vertex.Position[2] = Position.Z;
            Vertex.Normal[0] = Normal.X;
            Vertex.Normal[1] = Normal.Y;
            Vertex.Normal[2] = Normal.Z;
            Vertex.UV0[0] = U;
            Vertex.UV0[1] = V;
            Vertex.UV1[0] = U;
            Vertex.UV1[1] = V;
            Vertex.Color[0] = 255;
            Vertex.Color[1] = 255;
            Vertex.Color[2] = 255;
            Vertex.Color[3] = 255;
            Vertices.Add(Vertex);
        };

        const auto AddFace = [&Vertices, &Indices, &AddVertex](
            const FVector3f& P0,
            const FVector3f& P1,
            const FVector3f& P2,
            const FVector3f& P3,
            const FVector3f& Normal)
        {
            const uint16_t FirstVertex = static_cast<uint16_t>(Vertices.Num());
            AddVertex(P0, Normal, 0.0f, 0.0f);
            AddVertex(P1, Normal, 1.0f, 0.0f);
            AddVertex(P2, Normal, 1.0f, 1.0f);
            AddVertex(P3, Normal, 0.0f, 1.0f);

            // Each face owns four vertices so its normal remains flat and
            // independent from the normals on adjacent faces.
            Indices.Add(static_cast<uint16_t>(FirstVertex + 0));
            Indices.Add(static_cast<uint16_t>(FirstVertex + 1));
            Indices.Add(static_cast<uint16_t>(FirstVertex + 2));
            Indices.Add(static_cast<uint16_t>(FirstVertex + 0));
            Indices.Add(static_cast<uint16_t>(FirstVertex + 2));
            Indices.Add(static_cast<uint16_t>(FirstVertex + 3));
        };

        constexpr float HalfExtent = 1.0f;
        // -X face (camera-facing in the unrotated fixture).
        AddFace(
            FVector3f(-HalfExtent,  HalfExtent, -HalfExtent),
            FVector3f(-HalfExtent, -HalfExtent, -HalfExtent),
            FVector3f(-HalfExtent, -HalfExtent,  HalfExtent),
            FVector3f(-HalfExtent,  HalfExtent,  HalfExtent),
            FVector3f(-1.0f, 0.0f, 0.0f));
        // +X face.
        AddFace(
            FVector3f( HalfExtent, -HalfExtent, -HalfExtent),
            FVector3f( HalfExtent,  HalfExtent, -HalfExtent),
            FVector3f( HalfExtent,  HalfExtent,  HalfExtent),
            FVector3f( HalfExtent, -HalfExtent,  HalfExtent),
            FVector3f(1.0f, 0.0f, 0.0f));
        // -Y face.
        AddFace(
            FVector3f(-HalfExtent, -HalfExtent, -HalfExtent),
            FVector3f( HalfExtent, -HalfExtent, -HalfExtent),
            FVector3f( HalfExtent, -HalfExtent,  HalfExtent),
            FVector3f(-HalfExtent, -HalfExtent,  HalfExtent),
            FVector3f(0.0f, -1.0f, 0.0f));
        // +Y face.
        AddFace(
            FVector3f(-HalfExtent,  HalfExtent, -HalfExtent),
            FVector3f(-HalfExtent,  HalfExtent,  HalfExtent),
            FVector3f( HalfExtent,  HalfExtent,  HalfExtent),
            FVector3f( HalfExtent,  HalfExtent, -HalfExtent),
            FVector3f(0.0f, 1.0f, 0.0f));
        // +Z face.
        AddFace(
            FVector3f(-HalfExtent, -HalfExtent,  HalfExtent),
            FVector3f( HalfExtent, -HalfExtent,  HalfExtent),
            FVector3f( HalfExtent,  HalfExtent,  HalfExtent),
            FVector3f(-HalfExtent,  HalfExtent,  HalfExtent),
            FVector3f(0.0f, 0.0f, 1.0f));
        // -Z face.
        AddFace(
            FVector3f(-HalfExtent, -HalfExtent, -HalfExtent),
            FVector3f(-HalfExtent,  HalfExtent, -HalfExtent),
            FVector3f( HalfExtent,  HalfExtent, -HalfExtent),
            FVector3f( HalfExtent, -HalfExtent, -HalfExtent),
            FVector3f(0.0f, 0.0f, -1.0f));

        FRenderVertexLayout Layout;
        Layout.Stride = static_cast<uint16_t>(sizeof(FLightingCubeVertex));
        Layout.AttributeCount = 5;
        Layout.Attributes[0] = {
            ERenderVertexElement::Position,
            ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Position))
        };
        Layout.Attributes[1] = {
            ERenderVertexElement::Normal,
            ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Normal))
        };
        Layout.Attributes[2] = {
            ERenderVertexElement::TexCoord0,
            ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, UV0))
        };
        Layout.Attributes[3] = {
            ERenderVertexElement::TexCoord1,
            ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, UV1))
        };
        Layout.Attributes[4] = {
            ERenderVertexElement::Color0,
            ERenderVertexFormat::UNorm8x4,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Color))
        };

        if (Vertices.Num() != 24 || Indices.Num() != 36
            || !Mesh->SetVertexData(
                Layout, Vertices.GetData(),
                static_cast<uint32_t>(Vertices.Num()),
                "RenderTestLightingCubeVertices")
            || !Mesh->SetIndexData(
                Indices.GetData(),
                static_cast<uint32_t>(Indices.Num()),
                false,
                "RenderTestLightingCubeIndices"))
        {
            Destroy(Mesh);
            return nullptr;
        }

        Mesh->SetBounds(FVector3f::ZeroVector, std::sqrt(3.0f));
        return Mesh;
    }

    struct FPlanarShadowPoint
    {
        float X = 0.0f;
        float Y = 0.0f;
    };

    float Cross2D(
        const FPlanarShadowPoint& Origin,
        const FPlanarShadowPoint& A,
        const FPlanarShadowPoint& B)
    {
        return (A.X - Origin.X) * (B.Y - Origin.Y)
            - (A.Y - Origin.Y) * (B.X - Origin.X);
    }

    bool BuildDirectionalCubeShadowHull(
        const FTransform3f& CubeTransform,
        const FVector3f& LightRayDirection,
        float ReceiverHeight,
        TArray<FVector3f>& OutPolygon)
    {
        OutPolygon.Empty();
        if (LightRayDirection.Z >= -1.0e-4f)
            return false;

        constexpr float Corner = 1.0f;
        const FVector3f LocalCorners[] = {
            FVector3f(-Corner, -Corner, -Corner),
            FVector3f(-Corner, -Corner,  Corner),
            FVector3f(-Corner,  Corner, -Corner),
            FVector3f(-Corner,  Corner,  Corner),
            FVector3f( Corner, -Corner, -Corner),
            FVector3f( Corner, -Corner,  Corner),
            FVector3f( Corner,  Corner, -Corner),
            FVector3f( Corner,  Corner,  Corner)
        };

        std::vector<FPlanarShadowPoint> Projected;
        Projected.reserve(8);
        for (const FVector3f& LocalCorner : LocalCorners)
        {
            const FVector3f WorldCorner =
                CubeTransform.TransformPosition(LocalCorner);
            const float DistanceAlongRay =
                (ReceiverHeight - WorldCorner.Z) / LightRayDirection.Z;
            if (DistanceAlongRay < 0.0f)
                continue;

            const FVector3f ProjectedPoint =
                WorldCorner + LightRayDirection * DistanceAlongRay;
            Projected.push_back({ProjectedPoint.X, ProjectedPoint.Y});
        }

        if (Projected.size() < 3)
            return false;

        std::sort(Projected.begin(), Projected.end(),
            [](const FPlanarShadowPoint& A, const FPlanarShadowPoint& B)
            {
                return A.X < B.X || (A.X == B.X && A.Y < B.Y);
            });

        std::vector<FPlanarShadowPoint> Lower;
        std::vector<FPlanarShadowPoint> Upper;
        Lower.reserve(Projected.size());
        Upper.reserve(Projected.size());
        for (const FPlanarShadowPoint& Point : Projected)
        {
            while (Lower.size() >= 2
                && Cross2D(Lower[Lower.size() - 2], Lower.back(), Point) <= 1.0e-5f)
            {
                Lower.pop_back();
            }
            Lower.push_back(Point);
        }

        for (auto It = Projected.rbegin(); It != Projected.rend(); ++It)
        {
            while (Upper.size() >= 2
                && Cross2D(Upper[Upper.size() - 2], Upper.back(), *It) <= 1.0e-5f)
            {
                Upper.pop_back();
            }
            Upper.push_back(*It);
        }

        if (Lower.size() < 2 || Upper.size() < 2)
            return false;
        Lower.pop_back();
        Upper.pop_back();
        Lower.insert(Lower.end(), Upper.begin(), Upper.end());
        if (Lower.size() < 3)
            return false;

        OutPolygon.Reserve(static_cast<int32_t>(Lower.size()));
        for (const FPlanarShadowPoint& Point : Lower)
            OutPolygon.Add(FVector3f(Point.X, Point.Y, ReceiverHeight));
        return true;
    }

    RStaticMesh* CreateLightingFloorMesh(RWorld& World)
    {
        RStaticMesh* Mesh = NewObject<RStaticMesh>(&World);
        if (!Mesh)
            return nullptr;

        constexpr float MinX = -3.0f;
        constexpr float MaxX = 17.0f;
        constexpr float HalfWidth = 9.0f;
        constexpr float ReceiverHeight = 0.0f;
        const FLightingCubeVertex Vertices[] = {
            {{MinX, -HalfWidth, ReceiverHeight}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, {255, 255, 255, 255}},
            {{MaxX, -HalfWidth, ReceiverHeight}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}, {255, 255, 255, 255}},
            {{MaxX,  HalfWidth, ReceiverHeight}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 1.0f}, {255, 255, 255, 255}},
            {{MinX,  HalfWidth, ReceiverHeight}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {0.0f, 1.0f}, {255, 255, 255, 255}}
        };
        const uint16_t Indices[] = {0, 1, 2, 0, 2, 3};

        FRenderVertexLayout Layout;
        Layout.Stride = static_cast<uint16_t>(sizeof(FLightingCubeVertex));
        Layout.AttributeCount = 5;
        Layout.Attributes[0] = {
            ERenderVertexElement::Position, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Position))};
        Layout.Attributes[1] = {
            ERenderVertexElement::Normal, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Normal))};
        Layout.Attributes[2] = {
            ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, UV0))};
        Layout.Attributes[3] = {
            ERenderVertexElement::TexCoord1, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, UV1))};
        Layout.Attributes[4] = {
            ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Color))};

        if (!Mesh->SetVertexData(Layout, Vertices, 4, "RenderTestLightingFloorVertices")
            || !Mesh->SetIndexData(Indices, 6, false, "RenderTestLightingFloorIndices"))
        {
            Destroy(Mesh);
            return nullptr;
        }

        Mesh->SetBounds(FVector3f(7.0f, 0.0f, 0.0f), 15.2f);
        return Mesh;
    }

    RStaticMesh* CreateLightingShadowMesh(
        RWorld& World,
        const FTransform3f& CubeTransform,
        const FVector3f& LightRayDirection)
    {
        constexpr float ReceiverHeight = 0.018f;
        TArray<FVector3f> Hull;
        if (!BuildDirectionalCubeShadowHull(
                CubeTransform, LightRayDirection, ReceiverHeight, Hull))
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderTest/LightingCube] Could not project the cube onto the ground with the selected directional light.");
            return nullptr;
        }

        FVector3f Center = FVector3f::ZeroVector;
        for (const FVector3f& Point : Hull)
        {
            Center.X += Point.X / static_cast<float>(Hull.Num());
            Center.Y += Point.Y / static_cast<float>(Hull.Num());
        }
        Center.Z = ReceiverHeight;

        TArray<FLightingCubeVertex> Vertices;
        TArray<uint16_t> Indices;
        const uint16_t RingCount = static_cast<uint16_t>(Hull.Num());
        if (RingCount < 3 || RingCount > 64)
            return nullptr;

        const auto AddShadowVertex = [&Vertices](
            const FVector3f& Position,
            uint8_t Alpha)
        {
            FLightingCubeVertex Vertex{};
            Vertex.Position[0] = Position.X;
            Vertex.Position[1] = Position.Y;
            Vertex.Position[2] = Position.Z;
            Vertex.Normal[2] = 1.0f;
            Vertex.Color[3] = Alpha;
            Vertices.Add(Vertex);
        };

        // The inner hull forms the solid part of the projected occlusion.
        // An expanded second ring feathers its edge into the receiver plane.
        AddShadowVertex(Center, 112);
        for (const FVector3f& Point : Hull)
            AddShadowVertex(Point, 108);

        constexpr float FeatherScale = 1.30f;
        for (const FVector3f& Point : Hull)
        {
            const FVector3f FeatheredPoint(
                Center.X + (Point.X - Center.X) * FeatherScale,
                Center.Y + (Point.Y - Center.Y) * FeatherScale,
                ReceiverHeight);
            AddShadowVertex(FeatheredPoint, 0);
        }

        for (uint16_t Index = 0; Index < RingCount; ++Index)
        {
            const uint16_t Next = static_cast<uint16_t>((Index + 1) % RingCount);
            const uint16_t Inner = static_cast<uint16_t>(1 + Index);
            const uint16_t InnerNext = static_cast<uint16_t>(1 + Next);
            const uint16_t Outer = static_cast<uint16_t>(1 + RingCount + Index);
            const uint16_t OuterNext = static_cast<uint16_t>(1 + RingCount + Next);

            Indices.Add(0);
            Indices.Add(Inner);
            Indices.Add(InnerNext);
            Indices.Add(Inner);
            Indices.Add(Outer);
            Indices.Add(OuterNext);
            Indices.Add(Inner);
            Indices.Add(OuterNext);
            Indices.Add(InnerNext);
        }

        FRenderVertexLayout Layout;
        Layout.Stride = static_cast<uint16_t>(sizeof(FLightingCubeVertex));
        Layout.AttributeCount = 2;
        Layout.Attributes[0] = {
            ERenderVertexElement::Position, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Position))};
        Layout.Attributes[1] = {
            ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
            static_cast<uint16_t>(offsetof(FLightingCubeVertex, Color))};

        RStaticMesh* Mesh = NewObject<RStaticMesh>(&World);
        if (!Mesh
            || !Mesh->SetVertexData(
                Layout, Vertices.GetData(), static_cast<uint32_t>(Vertices.Num()),
                "RenderTestDirectionalShadowVertices")
            || !Mesh->SetIndexData(
                Indices.GetData(), static_cast<uint32_t>(Indices.Num()), false,
                "RenderTestDirectionalShadowIndices"))
        {
            if (Mesh)
                Destroy(Mesh);
            return nullptr;
        }

        float RadiusSquared = 0.0f;
        for (const FVector3f& Point : Hull)
        {
            const float DX = Point.X - Center.X;
            const float DY = Point.Y - Center.Y;
            RadiusSquared = std::max(RadiusSquared, DX * DX + DY * DY);
        }
        Mesh->SetBounds(Center, std::sqrt(RadiusSquared * FeatherScale * FeatherScale));
        return Mesh;
    }

}

bool CreateRenderTestLightingCubeScene(
    RWorld& World,
    RMaterialInterface& LightingMaterial,
    RMaterialInterface& ShadowMaterial)
{
    if (!CreateLightingCubeFreeFlyCamera(World))
        return false;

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

    const FRotator3f DirectionalLightRotation(-35.0f, 0.0f, 0.0f);
    DirectionalLight->SetRelativeRotation(DirectionalLightRotation);
    DirectionalLight->SetColor(FVector3f(1.0f, 0.91f, 0.78f));
    DirectionalLight->SetIntensity(0.95f);

    PointLight->SetRelativeLocation(FVector3f(3.5f, -2.4f, 3.1f));
    PointLight->SetColor(FVector3f(0.28f, 0.52f, 1.0f));
    PointLight->SetIntensity(2.2f);
    PointLight->SetRadius(7.5f);

    RStaticMesh* FloorMesh = CreateLightingFloorMesh(World);
    RStaticMesh* CubeMesh = CreateLightingCubeMesh(World);

    FTransform3f CubeTransform;
    CubeTransform.Translation = FVector3f(5.8f, 0.0f, 1.6f);
    CubeTransform.Rotation = FRotator3f(18.0f, 32.0f, 0.0f);
    CubeTransform.Scale = FVector3f(1.0f, 1.0f, 1.0f);

    const FVector3f LightRayDirection = FVector3f::RotateVector(
        FVector3f(1.0f, 0.0f, 0.0f), DirectionalLightRotation).GetSafeNormal();
    RStaticMesh* ShadowMesh = CreateLightingShadowMesh(
        World, CubeTransform, LightRayDirection);

    WObject* FloorObject = World.SpawnObject<WObject>();
    WObject* CubeObject = World.SpawnObject<WObject>();
    WObject* ShadowObject = World.SpawnObject<WObject>();
    if (!FloorMesh || !CubeMesh || !ShadowMesh
        || !FloorObject || !CubeObject || !ShadowObject)
    {
        if (FloorMesh) Destroy(FloorMesh);
        if (CubeMesh) Destroy(CubeMesh);
        if (ShadowMesh) Destroy(ShadowMesh);
        return false;
    }

    WStaticMeshComponent* FloorComponent =
        NewObject<WStaticMeshComponent>(FloorObject);
    WStaticMeshComponent* CubeComponent =
        NewObject<WStaticMeshComponent>(CubeObject);
    WStaticMeshComponent* ShadowComponent =
        NewObject<WStaticMeshComponent>(ShadowObject);
    if (!FloorComponent || !CubeComponent || !ShadowComponent
        || !FloorComponent->SetViewProjectionUniformName("u_viewProjection")
        || !FloorComponent->SetStaticMesh(FloorMesh)
        || !CubeComponent->SetViewProjectionUniformName("u_viewProjection")
        || !CubeComponent->SetStaticMesh(CubeMesh)
        || !ShadowComponent->SetViewProjectionUniformName("u_viewProjection")
        || !ShadowComponent->SetStaticMesh(ShadowMesh))
    {
        Destroy(FloorObject);
        Destroy(CubeObject);
        Destroy(ShadowObject);
        Destroy(FloorMesh);
        Destroy(CubeMesh);
        Destroy(ShadowMesh);
        return false;
    }

    FloorComponent->SetMaterial(&LightingMaterial);
    CubeComponent->SetWorldTransform(CubeTransform);
    CubeComponent->SetMaterial(&LightingMaterial);
    ShadowComponent->SetMaterial(&ShadowMaterial);

    TELOS_LOG(LogCore, Info,
        "[RenderTest/LightingCube] Created isolated lit-cube scene, ground receiver and feathered directional shadow.");
    return true;
}
