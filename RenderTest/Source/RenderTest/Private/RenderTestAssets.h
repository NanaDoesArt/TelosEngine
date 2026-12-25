#pragma once

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Templates/SharedObjectPtr.h"

struct FRenderTestAssets
{
    TSharedObjectPtr<RStaticMesh> ReferenceMesh;
    TSharedObjectPtr<RStaticMesh> StressMesh;
    TSharedObjectPtr<RStaticMesh> VertexReplacementMesh;
    TSharedObjectPtr<RStaticMesh> IndexReplacementMesh;

    TSharedObjectPtr<RTexture2D> NeutralTexture;
    TSharedObjectPtr<RTexture2D> AccentTexture;

    TSharedObjectPtr<RMaterial> ReferenceVertexColorMaterial;
    TSharedObjectPtr<RMaterialInstance> SceneMaterial;
    TSharedObjectPtr<RMaterialInstance> TextureReplacementMaterial;
    TSharedObjectPtr<RMaterialInstance> ShaderReplacementMaterial;
};

bool InitializeRenderTestAssets(
    bool bUniformAllocatorStress,
    FRenderTestAssets& OutAssets,
    FString* OutError = nullptr);


// Loads only the shader, neutral texture and material required by the isolated
// lighting-cube scene; the large stress-test assets are not created in this mode.
bool InitializeRenderTestLightingAssets(
    TSharedObjectPtr<RMaterial>& OutMaterial,
    TSharedObjectPtr<RMaterial>& OutShadowMaterial,
    FString* OutError = nullptr);
