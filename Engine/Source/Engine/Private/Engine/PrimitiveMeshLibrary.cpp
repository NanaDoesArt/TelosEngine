#include "Engine/PrimitiveMeshLibrary.h"

#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Async/ThreadContext.h"
#include "Object/Object.h"
#include "RenderCore/GPUResources.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace
{
    constexpr float Pi = 3.14159265358979323846f;
    constexpr uint32_t RadialSegments = 24;
    constexpr uint32_t SphereStacks = 16;
    constexpr uint32_t HemisphereStacks = 8;

    struct FPrimitiveVertex
    {
        float Position[3];
        float Normal[3];
        float UV0[2];
        float UV1[2];
        uint8_t Color[4];
    };

    void AddVertex(
        TArray<FPrimitiveVertex>& Vertices,
        const FVector3f& Position,
        const FVector3f& Normal,
        float U,
        float V)
    {
        FPrimitiveVertex Vertex{};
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
    }

    void AddTriangle(
        TArray<uint16_t>& Indices,
        uint32_t A,
        uint32_t B,
        uint32_t C)
    {
        Indices.Add(static_cast<uint16_t>(A));
        Indices.Add(static_cast<uint16_t>(B));
        Indices.Add(static_cast<uint16_t>(C));
    }

    void AddCubeFace(
        TArray<FPrimitiveVertex>& Vertices,
        TArray<uint16_t>& Indices,
        const FVector3f& P0,
        const FVector3f& P1,
        const FVector3f& P2,
        const FVector3f& P3,
        const FVector3f& Normal)
    {
        const uint32_t First = static_cast<uint32_t>(Vertices.Num());
        AddVertex(Vertices, P0, Normal, 0.0f, 0.0f);
        AddVertex(Vertices, P1, Normal, 1.0f, 0.0f);
        AddVertex(Vertices, P2, Normal, 1.0f, 1.0f);
        AddVertex(Vertices, P3, Normal, 0.0f, 1.0f);
        AddTriangle(Indices, First + 0, First + 1, First + 2);
        AddTriangle(Indices, First + 0, First + 2, First + 3);
    }

    void BuildCube(
        TArray<FPrimitiveVertex>& Vertices,
        TArray<uint16_t>& Indices)
    {
        constexpr float H = 1.0f;
        // Separate vertices per face preserve flat face normals and face-local UVs.
        AddCubeFace(Vertices, Indices,
            {-H,  H, -H}, {-H, -H, -H}, {-H, -H,  H}, {-H,  H,  H},
            {-1.0f, 0.0f, 0.0f});
        AddCubeFace(Vertices, Indices,
            { H, -H, -H}, { H,  H, -H}, { H,  H,  H}, { H, -H,  H},
            {1.0f, 0.0f, 0.0f});
        AddCubeFace(Vertices, Indices,
            {-H, -H, -H}, { H, -H, -H}, { H, -H,  H}, {-H, -H,  H},
            {0.0f, -1.0f, 0.0f});
        AddCubeFace(Vertices, Indices,
            {-H,  H, -H}, {-H,  H,  H}, { H,  H,  H}, { H,  H, -H},
            {0.0f, 1.0f, 0.0f});
        AddCubeFace(Vertices, Indices,
            {-H, -H,  H}, { H, -H,  H}, { H,  H,  H}, {-H,  H,  H},
            {0.0f, 0.0f, 1.0f});
        AddCubeFace(Vertices, Indices,
            {-H, -H, -H}, {-H,  H, -H}, { H,  H, -H}, { H, -H, -H},
            {0.0f, 0.0f, -1.0f});
    }

    void BuildPlane(
        TArray<FPrimitiveVertex>& Vertices,
        TArray<uint16_t>& Indices)
    {
        // Unit plane in local XY, centered at the origin, with +Z facing normal.
        AddVertex(Vertices, {-1.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.0f, 0.0f);
        AddVertex(Vertices, { 1.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 1.0f, 0.0f);
        AddVertex(Vertices, { 1.0f,  1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 1.0f, 1.0f);
        AddVertex(Vertices, {-1.0f,  1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.0f, 1.0f);
        AddTriangle(Indices, 0, 1, 2);
        AddTriangle(Indices, 0, 2, 3);
    }

    void BuildSphere(
        TArray<FPrimitiveVertex>& Vertices,
        TArray<uint16_t>& Indices)
    {
        const uint32_t RowSize = RadialSegments + 1;
        for (uint32_t Stack = 0; Stack <= SphereStacks; ++Stack)
        {
            const float V = static_cast<float>(Stack) / SphereStacks;
            const float Theta = Pi * V;
            const float SinTheta = std::sin(Theta);
            const float CosTheta = std::cos(Theta);

            for (uint32_t Slice = 0; Slice <= RadialSegments; ++Slice)
            {
                const float U = static_cast<float>(Slice) / RadialSegments;
                const float Phi = 2.0f * Pi * U;
                const FVector3f Normal(
                    SinTheta * std::cos(Phi),
                    SinTheta * std::sin(Phi),
                    CosTheta);
                AddVertex(Vertices, Normal, Normal, U, V);
            }
        }

        for (uint32_t Stack = 0; Stack < SphereStacks; ++Stack)
        {
            for (uint32_t Slice = 0; Slice < RadialSegments; ++Slice)
            {
                const uint32_t A = Stack * RowSize + Slice;
                const uint32_t B = A + RowSize;
                const uint32_t C = A + 1;
                const uint32_t D = B + 1;

                if (Stack != 0)
                    AddTriangle(Indices, A, B, C);
                if (Stack + 1 != SphereStacks)
                    AddTriangle(Indices, C, B, D);
            }
        }
    }

    void BuildCylinder(
        TArray<FPrimitiveVertex>& Vertices,
        TArray<uint16_t>& Indices)
    {
        for (uint32_t Slice = 0; Slice <= RadialSegments; ++Slice)
        {
            const float U = static_cast<float>(Slice) / RadialSegments;
            const float Phi = 2.0f * Pi * U;
            const float X = std::cos(Phi);
            const float Y = std::sin(Phi);
            const FVector3f Normal(X, Y, 0.0f);
            AddVertex(Vertices, {X, Y, -1.0f}, Normal, U, 0.0f);
            AddVertex(Vertices, {X, Y,  1.0f}, Normal, U, 1.0f);
        }

        for (uint32_t Slice = 0; Slice < RadialSegments; ++Slice)
        {
            const uint32_t A = Slice * 2;
            const uint32_t B = A + 2;
            const uint32_t C = B + 1;
            const uint32_t D = A + 1;
            AddTriangle(Indices, A, B, C);
            AddTriangle(Indices, A, C, D);
        }

        // Cap vertices are duplicated so the side's radial normals remain smooth.
        const uint32_t BottomCenter = static_cast<uint32_t>(Vertices.Num());
        AddVertex(Vertices, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, 0.5f, 0.5f);
        const uint32_t BottomRing = static_cast<uint32_t>(Vertices.Num());
        for (uint32_t Slice = 0; Slice <= RadialSegments; ++Slice)
        {
            const float U = static_cast<float>(Slice) / RadialSegments;
            const float Phi = 2.0f * Pi * U;
            const float X = std::cos(Phi);
            const float Y = std::sin(Phi);
            AddVertex(Vertices, {X, Y, -1.0f}, {0.0f, 0.0f, -1.0f},
                X * 0.5f + 0.5f, Y * 0.5f + 0.5f);
        }

        const uint32_t TopCenter = static_cast<uint32_t>(Vertices.Num());
        AddVertex(Vertices, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, 0.5f, 0.5f);
        const uint32_t TopRing = static_cast<uint32_t>(Vertices.Num());
        for (uint32_t Slice = 0; Slice <= RadialSegments; ++Slice)
        {
            const float U = static_cast<float>(Slice) / RadialSegments;
            const float Phi = 2.0f * Pi * U;
            const float X = std::cos(Phi);
            const float Y = std::sin(Phi);
            AddVertex(Vertices, {X, Y, 1.0f}, {0.0f, 0.0f, 1.0f},
                X * 0.5f + 0.5f, Y * 0.5f + 0.5f);
        }

        for (uint32_t Slice = 0; Slice < RadialSegments; ++Slice)
        {
            AddTriangle(Indices, BottomCenter, BottomRing + Slice + 1, BottomRing + Slice);
            AddTriangle(Indices, TopCenter, TopRing + Slice, TopRing + Slice + 1);
        }
    }

    void BuildCone(
        TArray<FPrimitiveVertex>& Vertices,
        TArray<uint16_t>& Indices)
    {
        // The cone points along +Z. Side facets use their face normal; the base
        // cap is separate so its normal and material response stay planar.
        for (uint32_t Slice = 0; Slice < RadialSegments; ++Slice)
        {
            const float U0 = static_cast<float>(Slice) / RadialSegments;
            const float U1 = static_cast<float>(Slice + 1) / RadialSegments;
            const float Phi0 = 2.0f * Pi * U0;
            const float Phi1 = 2.0f * Pi * U1;
            const float MidPhi = 0.5f * (Phi0 + Phi1);
            const FVector3f Normal = FVector3f(
                2.0f * std::cos(MidPhi),
                2.0f * std::sin(MidPhi),
                1.0f).GetSafeNormal();

            const uint32_t First = static_cast<uint32_t>(Vertices.Num());
            AddVertex(Vertices, {std::cos(Phi0), std::sin(Phi0), -1.0f}, Normal, U0, 0.0f);
            AddVertex(Vertices, {std::cos(Phi1), std::sin(Phi1), -1.0f}, Normal, U1, 0.0f);
            AddVertex(Vertices, {0.0f, 0.0f, 1.0f}, Normal, 0.5f * (U0 + U1), 1.0f);
            AddTriangle(Indices, First, First + 1, First + 2);
        }

        const uint32_t Center = static_cast<uint32_t>(Vertices.Num());
        AddVertex(Vertices, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, 0.5f, 0.5f);
        const uint32_t Ring = static_cast<uint32_t>(Vertices.Num());
        for (uint32_t Slice = 0; Slice <= RadialSegments; ++Slice)
        {
            const float U = static_cast<float>(Slice) / RadialSegments;
            const float Phi = 2.0f * Pi * U;
            const float X = std::cos(Phi);
            const float Y = std::sin(Phi);
            AddVertex(Vertices, {X, Y, -1.0f}, {0.0f, 0.0f, -1.0f},
                X * 0.5f + 0.5f, Y * 0.5f + 0.5f);
        }

        for (uint32_t Slice = 0; Slice < RadialSegments; ++Slice)
            AddTriangle(Indices, Center, Ring + Slice + 1, Ring + Slice);
    }

    void BuildCapsule(
        TArray<FPrimitiveVertex>& Vertices,
        TArray<uint16_t>& Indices)
    {
        struct FCapsuleProfile
        {
            float Radius;
            float Z;
            float NormalRadius;
            float NormalZ;
        };

        constexpr float Radius = 0.5f;
        constexpr float CylinderHalfHeight = 0.5f;
        TArray<FCapsuleProfile> Profile;
        Profile.Reserve(HemisphereStacks * 2 + 2);

        for (uint32_t Step = 0; Step <= HemisphereStacks; ++Step)
        {
            const float Angle = (0.5f * Pi) * static_cast<float>(Step) / HemisphereStacks;
            Profile.Add({
                Radius * std::sin(Angle),
                CylinderHalfHeight + Radius * std::cos(Angle),
                std::sin(Angle),
                std::cos(Angle)
            });
        }

        for (uint32_t Step = 0; Step <= HemisphereStacks; ++Step)
        {
            const float Angle = (0.5f * Pi) * static_cast<float>(Step) / HemisphereStacks;
            Profile.Add({
                Radius * std::cos(Angle),
                -CylinderHalfHeight - Radius * std::sin(Angle),
                std::cos(Angle),
                -std::sin(Angle)
            });
        }

        const uint32_t RowSize = RadialSegments + 1;
        const uint32_t RowCount = static_cast<uint32_t>(Profile.Num());
        for (uint32_t Row = 0; Row < RowCount; ++Row)
        {
            const FCapsuleProfile& Ring = Profile[Row];
            const float V = static_cast<float>(Row) / (RowCount - 1);
            for (uint32_t Slice = 0; Slice <= RadialSegments; ++Slice)
            {
                const float U = static_cast<float>(Slice) / RadialSegments;
                const float Phi = 2.0f * Pi * U;
                const float X = std::cos(Phi);
                const float Y = std::sin(Phi);
                AddVertex(
                    Vertices,
                    {Ring.Radius * X, Ring.Radius * Y, Ring.Z},
                    {Ring.NormalRadius * X, Ring.NormalRadius * Y, Ring.NormalZ},
                    U, V);
            }
        }

        for (uint32_t Row = 0; Row + 1 < RowCount; ++Row)
        {
            for (uint32_t Slice = 0; Slice < RadialSegments; ++Slice)
            {
                const uint32_t A = Row * RowSize + Slice;
                const uint32_t B = A + RowSize;
                const uint32_t C = A + 1;
                const uint32_t D = B + 1;
                if (Row != 0)
                    AddTriangle(Indices, A, B, C);
                if (Row + 2 != RowCount)
                    AddTriangle(Indices, C, B, D);
            }
        }
    }

    FRenderVertexLayout MakePrimitiveVertexLayout()
    {
        FRenderVertexLayout Layout;
        Layout.Stride = static_cast<uint16_t>(sizeof(FPrimitiveVertex));
        Layout.AttributeCount = 5;
        Layout.Attributes[0] = {
            ERenderVertexElement::Position, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FPrimitiveVertex, Position))};
        Layout.Attributes[1] = {
            ERenderVertexElement::Normal, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FPrimitiveVertex, Normal))};
        Layout.Attributes[2] = {
            ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FPrimitiveVertex, UV0))};
        Layout.Attributes[3] = {
            ERenderVertexElement::TexCoord1, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FPrimitiveVertex, UV1))};
        Layout.Attributes[4] = {
            ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
            static_cast<uint16_t>(offsetof(FPrimitiveVertex, Color))};
        return Layout;
    }
}

FPrimitiveMeshLibrary::FPrimitiveMeshLibrary(REngine& InEngine)
    : Engine(&InEngine)
{
}

RStaticMesh* FPrimitiveMeshLibrary::Get(EPrimitiveMeshType Type)
{
    FThreadContext::CheckGameThread("FPrimitiveMeshLibrary::Get");
    const uint8_t Index = static_cast<uint8_t>(Type);
    if (!Engine || Index >= 6)
        return nullptr;

    if (!CachedMeshes[Index])
        CachedMeshes[Index] = Create(Type);
    return CachedMeshes[Index];
}

bool FPrimitiveMeshLibrary::FindType(
    const RStaticMesh* Mesh,
    EPrimitiveMeshType& OutType) const
{
    FThreadContext::CheckGameThread("FPrimitiveMeshLibrary::FindType");
    if (!Mesh)
        return false;

    for (uint8_t Index = 0; Index < 6; ++Index)
    {
        if (CachedMeshes[Index] == Mesh)
        {
            OutType = static_cast<EPrimitiveMeshType>(Index);
            return true;
        }
    }
    return false;
}

RStaticMesh* FPrimitiveMeshLibrary::Create(EPrimitiveMeshType Type)
{
    if (!Engine)
        return nullptr;

    TArray<FPrimitiveVertex> Vertices;
    TArray<uint16_t> Indices;
    Vertices.Reserve(1024);
    Indices.Reserve(4096);

    FVector3f BoundsCenter = FVector3f::ZeroVector;
    float BoundsRadius = 0.0f;
    const char* DebugName = nullptr;

    switch (Type)
    {
    case EPrimitiveMeshType::Cube:
        DebugName = "EnginePrimitiveCube";
        BuildCube(Vertices, Indices);
        BoundsRadius = std::sqrt(3.0f);
        break;
    case EPrimitiveMeshType::Plane:
        DebugName = "EnginePrimitivePlane";
        BuildPlane(Vertices, Indices);
        BoundsRadius = std::sqrt(2.0f);
        break;
    case EPrimitiveMeshType::Sphere:
        DebugName = "EnginePrimitiveSphere";
        BuildSphere(Vertices, Indices);
        BoundsRadius = 1.0f;
        break;
    case EPrimitiveMeshType::Cylinder:
        DebugName = "EnginePrimitiveCylinder";
        BuildCylinder(Vertices, Indices);
        BoundsRadius = std::sqrt(2.0f);
        break;
    case EPrimitiveMeshType::Cone:
        DebugName = "EnginePrimitiveCone";
        BuildCone(Vertices, Indices);
        BoundsRadius = std::sqrt(2.0f);
        break;
    case EPrimitiveMeshType::Capsule:
        DebugName = "EnginePrimitiveCapsule";
        BuildCapsule(Vertices, Indices);
        BoundsRadius = std::sqrt(1.25f);
        break;
    default:
        return nullptr;
    }

    // Every built-in primitive stays comfortably within the 16-bit index domain.
    if (Vertices.IsEmpty() || Indices.IsEmpty() || static_cast<uint32_t>(Vertices.Num()) > UINT16_MAX)
        return nullptr;

    RStaticMesh* Mesh = NewObject<RStaticMesh>(Engine);
    if (!Mesh)
        return nullptr;

    const FRenderVertexLayout Layout = MakePrimitiveVertexLayout();
    if (!Mesh->SetVertexData(
            Layout, Vertices.GetData(), static_cast<uint32_t>(Vertices.Num()), DebugName)
        || !Mesh->SetIndexData(
            Indices.GetData(), static_cast<uint32_t>(Indices.Num()), false, DebugName))
    {
        Destroy(Mesh);
        return nullptr;
    }

    Mesh->SetBounds(BoundsCenter, BoundsRadius);
    return Mesh;
}

void FPrimitiveMeshLibrary::Reset()
{
    FThreadContext::CheckGameThread("FPrimitiveMeshLibrary::Reset");
    for (RStaticMesh*& Mesh : CachedMeshes)
    {
        if (Mesh)
        {
            Destroy(Mesh);
            Mesh = nullptr;
        }
    }
}
