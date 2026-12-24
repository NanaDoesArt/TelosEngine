#include "GameFramework/Components/MeshComponent.h"

#include "Async/ThreadContext.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Materials/Shader.h"

namespace
{
    bool ResolveMaterialShaderSource(
        RMaterialInterface* Material,
        FShaderProgramSourceDesc& OutSource)
    {
        OutSource = FShaderProgramSourceDesc();

        // Material instances form a path-backed parent chain. Resolve it while
        // still on the Game Thread; no RObject or asset-manager access crosses
        // into the render scene snapshot.
        RMaterialInterface* Current = Material;
        for (uint32_t Depth = 0; Current && Depth < 32; ++Depth)
        {
            if (RMaterialInstance* Instance = Cast<RMaterialInstance>(Current))
            {
                FString Error;
                Current = Instance->LoadParent(&Error);
                if (!Current)
                {
                    TELOS_LOG(LogCore, Warning,
                        "[Materials] Could not resolve material instance parent: {}",
                        Error.CStr());
                    return false;
                }
                continue;
            }

            RMaterial* BaseMaterial = Cast<RMaterial>(Current);
            if (!BaseMaterial)
                return false;

            FString Error;
            RShader* Shader = BaseMaterial->LoadShader(&Error);
            if (!Shader)
            {
                TELOS_LOG(LogCore, Warning,
                    "[Materials] Could not load material shader: {}",
                    Error.CStr());
                return false;
            }

            if (!Shader->IsGraphics())
            {
                TELOS_LOG(LogCore, Warning,
                    "[Materials] Material shader '{}' is not a valid graphics shader.",
                    Shader->GetSourcePath().CStr());
                return false;
            }

            OutSource.VertexSourcePath = Shader->GetSourcePath();
            OutSource.FragmentSourcePath = Shader->GetSourcePath();
            OutSource.ShaderSourceIdentity = Shader->GetSourcePath();
            OutSource.VertexEntryPoint = Shader->GetVertexEntryPoint();
            OutSource.FragmentEntryPoint = Shader->GetFragmentEntryPoint();
            OutSource.DebugName = Shader->GetSourcePath();
            return OutSource.IsGraphics();
        }

        if (Current)
            TELOS_LOG(LogCore, Warning,
                "[Materials] Material parent chain exceeded the maximum depth.");
        return false;
    }
}

void WMeshComponent::SetMaterial(RMaterialInterface* InMaterial)
{
    FThreadContext::CheckGameThread("void WMeshComponent::SetMaterial");

    if (Material.Get() == InMaterial)
        return;

    Material = InMaterial;
    RefreshMaterialShaderSource();
}

void WMeshComponent::RefreshMaterialShaderSource()
{
    FThreadContext::CheckGameThread("void WMeshComponent::RefreshMaterialShaderSource");

    FShaderProgramSourceDesc Source;
    if (RMaterialInterface* AssignedMaterial = Material.Get())
        ResolveMaterialShaderSource(AssignedMaterial, Source);
    SetMaterialShaderSource(Source);
}

void WMeshComponent::OnRegister()
{
    FThreadContext::CheckGameThread("void WMeshComponent::OnRegister");
    // Reflected properties may have been restored from an asset before the
    // component enters a World, so resolve the material before registration
    // captures the initial primitive snapshot.
    RefreshMaterialShaderSource();
    Super::OnRegister();
}
