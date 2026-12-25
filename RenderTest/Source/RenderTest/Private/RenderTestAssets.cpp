#include "RenderTestAssets.h"

#include "AssetManager.h"
#include "Materials/Material.h"
#include "Materials/Shader.h"
#include "RenderCore/RenderState.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include "Math/Math.h"

#include <cmath>

namespace
{
    struct FRenderTestVertex
    {
        float Position[3];
        float Normal[3];
        float UV0[2];
        float UV1[2];
        uint8_t Color[4];
    };

    constexpr uint32_t PrimitiveCount = 16384;
    constexpr uint32_t UniqueTriangleCount = PrimitiveCount / 2;
    constexpr uint32_t BatchVariantCount = 128;
    constexpr uint32_t IndexTriangleCount = UniqueTriangleCount + BatchVariantCount;
    constexpr uint32_t IndexCount = IndexTriangleCount * 3;

    constexpr std::array<FRenderTestVertex, 3> MakeStressVertices()
    {
        return {{
            {{-0.75f, -0.75f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, {255, 92, 126, 255}},
            {{-0.75f,  0.75f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}, {92, 255, 164, 255}},
            {{ 0.75f,  0.00f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {0.5f, 1.0f}, {104, 142, 255, 255}}
        }};
    }

    constexpr std::array<FRenderTestVertex, 3> MakeReferenceVertices()
    {
        return {{
            {{5.0f, -2.5f, -1.5f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, {255, 51, 51, 255}},
            {{5.0f,  2.5f, -1.5f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}, {51, 255, 51, 255}},
            {{5.0f,  0.0f,  2.0f}, {1.0f, 0.0f, 0.0f}, {0.5f, 1.0f}, {0.5f, 1.0f}, {51, 102, 255, 255}}
        }};
    }

    FRenderVertexLayout MakeVertexLayout()
    {
        FRenderVertexLayout Layout;
        Layout.Stride = static_cast<uint16_t>(sizeof(FRenderTestVertex));
        Layout.AttributeCount = 5;
        Layout.Attributes[0] = {
            ERenderVertexElement::Position, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FRenderTestVertex, Position))};
        Layout.Attributes[1] = {
            ERenderVertexElement::Normal, ERenderVertexFormat::Float3,
            static_cast<uint16_t>(offsetof(FRenderTestVertex, Normal))};
        Layout.Attributes[2] = {
            ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FRenderTestVertex, UV0))};
        Layout.Attributes[3] = {
            ERenderVertexElement::TexCoord1, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FRenderTestVertex, UV1))};
        Layout.Attributes[4] = {
            ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
            static_cast<uint16_t>(offsetof(FRenderTestVertex, Color))};
        return Layout;
    }

    void SetBounds(RStaticMesh& Mesh, const std::array<FRenderTestVertex, 3>& Vertices)
    {
        FVector3f Center = FVector3f::ZeroVector;
        for (const FRenderTestVertex& Vertex : Vertices)
        {
            Center.X += Vertex.Position[0] / 3.0f;
            Center.Y += Vertex.Position[1] / 3.0f;
            Center.Z += Vertex.Position[2] / 3.0f;
        }

        float RadiusSquared = 0.0f;
        for (const FRenderTestVertex& Vertex : Vertices)
        {
            const float X = Vertex.Position[0] - Center.X;
            const float Y = Vertex.Position[1] - Center.Y;
            const float Z = Vertex.Position[2] - Center.Z;
            const float DistanceSquared = X * X + Y * Y + Z * Z;
            if (DistanceSquared > RadiusSquared)
                RadiusSquared = DistanceSquared;
        }
        Mesh.SetBounds(Center, std::sqrt(RadiusSquared));
    }

    template <typename TAsset, typename TInitializer>
    TAsset* LoadOrCreateAsset(
        const FString& AssetPath,
        TInitializer&& Initialize,
        FString* OutError)
    {
        FAssetManager& Manager = FAssetManager::Get();
        if (Manager.GetAssetRegistry().FindAssetData(AssetPath))
            return Manager.LoadAsset<TAsset>(AssetPath, OutError);

        TAsset* Asset = Manager.CreateAsset<TAsset>(AssetPath, OutError);
        if (!Asset)
            return nullptr;

        if (!Initialize(*Asset) || !Manager.SaveAsset(Asset, OutError))
        {
            Destroy(Asset);
            return nullptr;
        }
        return Asset;
    }

    bool LoadShader(
        const FString& Path,
        const FString& VertexEntryPoint,
        const FString& FragmentEntryPoint,
        FString* OutError,
        const char* SourcePath = "RenderTestScene.slang")
    {
        RShader* Shader = LoadOrCreateAsset<RShader>(
            Path,
            [&](RShader& NewShader)
            {
                NewShader.SetSourcePath(SourcePath);
                NewShader.SetVertexEntryPoint(VertexEntryPoint);
                NewShader.SetFragmentEntryPoint(FragmentEntryPoint);
                return true;
            },
            OutError);
        return Shader && Shader->IsGraphics()
            && Shader->GetSourcePath() == SourcePath
            && Shader->GetVertexEntryPoint() == VertexEntryPoint
            && Shader->GetFragmentEntryPoint() == FragmentEntryPoint;
    }

    bool LoadTexture(
        const FString& Path,
        const std::array<uint8_t, 4>& Pixel,
        FString* OutError,
        RTexture2D*& OutTexture)
    {
        OutTexture = LoadOrCreateAsset<RTexture2D>(
            Path,
            [&](RTexture2D& NewTexture)
            {
                return NewTexture.SetSourceData(
                    1, 1, EPixelFormat::RGBA8, Pixel.data(),
                    static_cast<uint32_t>(Pixel.size()));
            },
            OutError);
        return OutTexture && OutTexture->HasSourceData();
    }

    bool LoadMesh(
        const FString& Path,
        const std::array<FRenderTestVertex, 3>& Vertices,
        const TArray<uint16_t>& Indices,
        FString* OutError,
        RStaticMesh*& OutMesh)
    {
        OutMesh = LoadOrCreateAsset<RStaticMesh>(
            Path,
            [&](RStaticMesh& NewMesh)
            {
                return NewMesh.SetVertexData(
                        MakeVertexLayout(), Vertices.data(),
                        static_cast<uint32_t>(Vertices.size()), "RenderTestAssetMesh")
                    && NewMesh.SetIndexData(
                        Indices.GetData(), static_cast<uint32_t>(Indices.Num()),
                        false, "RenderTestAssetIndices")
                    && (SetBounds(NewMesh, Vertices), true);
            },
            OutError);
        return OutMesh && OutMesh->HasSourceGeometry();
    }

    bool LoadMaterial(
        const FString& Path,
        const FString& ShaderPath,
        const FString& TexturePath,
        FString* OutError)
    {
        RMaterial* Material = LoadOrCreateAsset<RMaterial>(
            Path,
            [&](RMaterial& NewMaterial)
            {
                FRenderPipelineState PipelineState;
                PipelineState.CullMode = ERenderCullMode::None;
                PipelineState.bDepthTest = true;
                PipelineState.bDepthWrite = true;
                PipelineState.bBlendEnabled = false;
                NewMaterial.SetShaderPath(ShaderPath);
                NewMaterial.SetPipelineState(PipelineState);
                constexpr float Tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                return NewMaterial.SetColorParameter("u_tint", Tint)
                    && NewMaterial.SetTextureParameter("u_baseColorTexture", TexturePath);
            },
            OutError);
        return Material != nullptr;
    }


    bool LoadShadowMaterial(
        const FString& Path,
        const FString& ShaderPath,
        FString* OutError)
    {
        RMaterial* Material = LoadOrCreateAsset<RMaterial>(
            Path,
            [&](RMaterial& NewMaterial)
            {
                FRenderPipelineState PipelineState;
                PipelineState.CullMode = ERenderCullMode::None;
                PipelineState.bDepthTest = true;
                PipelineState.bDepthWrite = false;
                PipelineState.bBlendEnabled = true;

                FRenderBlendAttachmentState BlendState;
                BlendState.bEnabled = true;
                BlendState.SourceColor = ERenderBlendFactor::SourceAlpha;
                BlendState.DestinationColor = ERenderBlendFactor::OneMinusSourceAlpha;
                BlendState.ColorOperation = ERenderBlendOperation::Add;
                BlendState.SourceAlpha = ERenderBlendFactor::One;
                BlendState.DestinationAlpha = ERenderBlendFactor::OneMinusSourceAlpha;
                BlendState.AlphaOperation = ERenderBlendOperation::Add;
                PipelineState.ColorBlendStates.Add(BlendState);

                NewMaterial.SetShaderPath(ShaderPath);
                NewMaterial.SetPipelineState(PipelineState);
                return true;
            },
            OutError);
        return Material != nullptr;
    }

    bool LoadVertexColorMaterial(
        const FString& Path,
        const FString& ShaderPath,
        FString* OutError)
    {
        RMaterial* Material = LoadOrCreateAsset<RMaterial>(
            Path,
            [&](RMaterial& NewMaterial)
            {
                FRenderPipelineState PipelineState;
                PipelineState.CullMode = ERenderCullMode::None;
                PipelineState.bDepthTest = true;
                PipelineState.bDepthWrite = true;
                PipelineState.bBlendEnabled = false;
                NewMaterial.SetShaderPath(ShaderPath);
                NewMaterial.SetPipelineState(PipelineState);
                return true;
            },
            OutError);
        return Material != nullptr;
    }

    bool LoadMaterialInstance(
        const FString& Path,
        const FString& ParentPath,
        const FString* TextureOverride,
        FString* OutError,
        RMaterialInstance*& OutInstance)
    {
        OutInstance = LoadOrCreateAsset<RMaterialInstance>(
            Path,
            [&](RMaterialInstance& NewInstance)
            {
                NewInstance.SetParentPath(ParentPath);
                return !TextureOverride
                    || NewInstance.SetTextureParameter("u_baseColorTexture", *TextureOverride);
            },
            OutError);
        return OutInstance != nullptr;
    }
}

bool InitializeRenderTestAssets(
    bool bUniformAllocatorStress,
    FRenderTestAssets& OutAssets,
    FString* OutError)
{
    if (OutError)
        OutError->Empty();

    FAssetManager& Manager = FAssetManager::Get();
    if (!Manager.IsPackageMounted(FAssetManager::ProjectContentPackagePath))
    {
        if (OutError)
            *OutError = FString("The /Project content package must be mounted before test assets are loaded.");
        return false;
    }

    if (!LoadShader("/Project/RenderTest/Shaders/ReferenceVertexColor",
            "VSVertexColor", "PSVertexColor", OutError)
        || !LoadShader("/Project/RenderTest/Shaders/Scene", "VSMain", "PSMain", OutError)
        || !LoadShader("/Project/RenderTest/Shaders/SceneUniformStress",
            "VSUniformAllocatorStress", "PSMain", OutError)
        || !LoadShader("/Project/RenderTest/Shaders/SceneAlternate",
            "VSMain", "PSAlternate", OutError)
        || !LoadShader("/Project/RenderTest/Shaders/SceneAlternateUniformStress",
            "VSUniformAllocatorStress", "PSAlternate", OutError))
        return false;

    RTexture2D* NeutralTexture = nullptr;
    RTexture2D* AccentTexture = nullptr;
    if (!LoadTexture("/Project/RenderTest/Textures/NeutralGray",
            {{192, 192, 192, 255}}, OutError, NeutralTexture)
        || !LoadTexture("/Project/RenderTest/Textures/Accent",
            {{255, 128, 192, 255}}, OutError, AccentTexture))
        return false;

    TArray<uint16_t> StressIndices;
    StressIndices.SetNum(static_cast<int32_t>(IndexCount));
    for (uint32_t TriangleIndex = 0; TriangleIndex < IndexTriangleCount; ++TriangleIndex)
    {
        const uint32_t FirstIndex = TriangleIndex * 3;
        StressIndices[static_cast<int32_t>(FirstIndex + 0)] = 0;
        StressIndices[static_cast<int32_t>(FirstIndex + 1)] = 1;
        StressIndices[static_cast<int32_t>(FirstIndex + 2)] = 2;
    }

    TArray<uint16_t> RotatedIndices;
    RotatedIndices.SetNum(static_cast<int32_t>(IndexCount));
    for (uint32_t TriangleIndex = 0; TriangleIndex < IndexTriangleCount; ++TriangleIndex)
    {
        const uint32_t FirstIndex = TriangleIndex * 3;
        RotatedIndices[static_cast<int32_t>(FirstIndex + 0)] = 1;
        RotatedIndices[static_cast<int32_t>(FirstIndex + 1)] = 2;
        RotatedIndices[static_cast<int32_t>(FirstIndex + 2)] = 0;
    }

    auto StressVertices = MakeStressVertices();
    auto VertexReplacement = StressVertices;
    for (FRenderTestVertex& Vertex : VertexReplacement)
    {
        const uint8_t OriginalRed = Vertex.Color[0];
        Vertex.Color[0] = Vertex.Color[2];
        Vertex.Color[2] = static_cast<uint8_t>(OriginalRed / 2);
    }

    RStaticMesh* ReferenceMesh = nullptr;
    RStaticMesh* StressMesh = nullptr;
    RStaticMesh* VertexReplacementMesh = nullptr;
    RStaticMesh* IndexReplacementMesh = nullptr;
    TArray<uint16_t> ReferenceIndices;
    ReferenceIndices.Add(0);
    ReferenceIndices.Add(1);
    ReferenceIndices.Add(2);
    if (!LoadMesh("/Project/RenderTest/Meshes/ReferenceTriangle",
            MakeReferenceVertices(), ReferenceIndices, OutError, ReferenceMesh))
        return false;

    if (!LoadMesh("/Project/RenderTest/Meshes/StressTriangle",
            StressVertices, StressIndices, OutError, StressMesh)
        || !LoadMesh("/Project/RenderTest/Meshes/VertexReplacement",
            VertexReplacement, StressIndices, OutError, VertexReplacementMesh)
        || !LoadMesh("/Project/RenderTest/Meshes/IndexReplacement",
            StressVertices, RotatedIndices, OutError, IndexReplacementMesh))
        return false;

    if (!LoadVertexColorMaterial(
            "/Project/RenderTest/Materials/ReferenceVertexColor",
            "/Project/RenderTest/Shaders/ReferenceVertexColor", OutError)
        || !LoadMaterial("/Project/RenderTest/Materials/Scene",
            "/Project/RenderTest/Shaders/Scene",
            "/Project/RenderTest/Textures/NeutralGray", OutError)
        || !LoadMaterial("/Project/RenderTest/Materials/SceneUniformStress",
            "/Project/RenderTest/Shaders/SceneUniformStress",
            "/Project/RenderTest/Textures/NeutralGray", OutError)
        || !LoadMaterial("/Project/RenderTest/Materials/SceneAlternate",
            "/Project/RenderTest/Shaders/SceneAlternate",
            "/Project/RenderTest/Textures/NeutralGray", OutError)
        || !LoadMaterial("/Project/RenderTest/Materials/SceneAlternateUniformStress",
            "/Project/RenderTest/Shaders/SceneAlternateUniformStress",
            "/Project/RenderTest/Textures/NeutralGray", OutError))
        return false;

    RMaterialInstance* SceneInstance = nullptr;
    RMaterialInstance* StressInstance = nullptr;
    RMaterialInstance* TextureInstance = nullptr;
    RMaterialInstance* TextureStressInstance = nullptr;
    RMaterialInstance* ShaderInstance = nullptr;
    RMaterialInstance* ShaderStressInstance = nullptr;
    const FString AccentTexturePath("/Project/RenderTest/Textures/Accent");
    if (!LoadMaterialInstance("/Project/RenderTest/Materials/SceneInstance",
            "/Project/RenderTest/Materials/Scene", nullptr, OutError, SceneInstance)
        || !LoadMaterialInstance("/Project/RenderTest/Materials/SceneUniformStressInstance",
            "/Project/RenderTest/Materials/SceneUniformStress", nullptr, OutError, StressInstance)
        || !LoadMaterialInstance("/Project/RenderTest/Materials/TextureReplacement",
            "/Project/RenderTest/Materials/Scene", &AccentTexturePath, OutError, TextureInstance)
        || !LoadMaterialInstance("/Project/RenderTest/Materials/TextureReplacementUniformStress",
            "/Project/RenderTest/Materials/SceneUniformStress",
            &AccentTexturePath, OutError, TextureStressInstance)
        || !LoadMaterialInstance("/Project/RenderTest/Materials/ShaderReplacement",
            "/Project/RenderTest/Materials/SceneAlternate", nullptr, OutError, ShaderInstance)
        || !LoadMaterialInstance("/Project/RenderTest/Materials/ShaderReplacementUniformStress",
            "/Project/RenderTest/Materials/SceneAlternateUniformStress", nullptr,
            OutError, ShaderStressInstance))
        return false;

    OutAssets.ReferenceMesh = ReferenceMesh;
    OutAssets.ReferenceVertexColorMaterial =
        Manager.LoadAsset<RMaterial>("/Project/RenderTest/Materials/ReferenceVertexColor", OutError);
    OutAssets.StressMesh = StressMesh;
    OutAssets.VertexReplacementMesh = VertexReplacementMesh;
    OutAssets.IndexReplacementMesh = IndexReplacementMesh;
    OutAssets.NeutralTexture = NeutralTexture;
    OutAssets.AccentTexture = AccentTexture;
    OutAssets.SceneMaterial = bUniformAllocatorStress ? StressInstance : SceneInstance;
    OutAssets.TextureReplacementMaterial =
        bUniformAllocatorStress ? TextureStressInstance : TextureInstance;
    OutAssets.ShaderReplacementMaterial =
        bUniformAllocatorStress ? ShaderStressInstance : ShaderInstance;
    return OutAssets.ReferenceMesh.IsValid()
        && OutAssets.StressMesh.IsValid()
        && OutAssets.VertexReplacementMesh.IsValid()
        && OutAssets.IndexReplacementMesh.IsValid()
        && OutAssets.NeutralTexture.IsValid()
        && OutAssets.AccentTexture.IsValid()
        && OutAssets.ReferenceVertexColorMaterial.IsValid()
        && OutAssets.SceneMaterial.IsValid()
        && OutAssets.TextureReplacementMaterial.IsValid()
        && OutAssets.ShaderReplacementMaterial.IsValid();
}


bool InitializeRenderTestLightingAssets(
    TSharedObjectPtr<RMaterial>& OutMaterial,
    TSharedObjectPtr<RMaterial>& OutShadowMaterial,
    FString* OutError)
{
    OutMaterial.Reset();
    OutShadowMaterial.Reset();
    if (OutError)
        OutError->Empty();

    FAssetManager& Manager = FAssetManager::Get();
    if (!Manager.IsPackageMounted(FAssetManager::ProjectContentPackagePath))
    {
        if (OutError)
            *OutError = FString("The /Project content package must be mounted before lighting assets are loaded.");
        return false;
    }

    if (!LoadShader(
            "/Project/RenderTest/Shaders/LightingCube",
            "VSMain", "PSMain", OutError,
            "RenderTestLightingCube.slang")
        || !LoadShader(
            "/Project/RenderTest/Shaders/LightingShadow",
            "VSMain", "PSMain", OutError,
            "RenderTestShadow.slang"))
    {
        return false;
    }

    RTexture2D* NeutralTexture = nullptr;
    if (!LoadTexture(
            "/Project/RenderTest/Textures/NeutralGray",
            {{192, 192, 192, 255}},
            OutError,
            NeutralTexture))
    {
        return false;
    }

    if (!LoadMaterial(
            "/Project/RenderTest/Materials/LightingCube",
            "/Project/RenderTest/Shaders/LightingCube",
            "/Project/RenderTest/Textures/NeutralGray",
            OutError)
        || !LoadShadowMaterial(
            "/Project/RenderTest/Materials/LightingShadow",
            "/Project/RenderTest/Shaders/LightingShadow",
            OutError))
    {
        return false;
    }

    RMaterial* Material = Manager.LoadAsset<RMaterial>(
        "/Project/RenderTest/Materials/LightingCube", OutError);
    RMaterial* ShadowMaterial = Manager.LoadAsset<RMaterial>(
        "/Project/RenderTest/Materials/LightingShadow", OutError);
    if (!Material || !ShadowMaterial)
        return false;

    OutMaterial = Material;
    OutShadowMaterial = ShadowMaterial;
    return OutMaterial.IsValid() && OutShadowMaterial.IsValid();
}
