#include "Materials/MaterialResolver.h"

#include "Async/ThreadContext.h"
#include "AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Shader.h"
#include "Config/ConfigSystem.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace
{
    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Material resolution failed.");
        return false;
    }

    bool ApplyMaterialParameters(
        RMaterialInterface& Source,
        REngine* Engine,
        FMaterial& OutMaterial,
        FString* OutError)
    {
        for (const FMaterialParameter& Parameter : Source.GetParameters())
        {
            if (Parameter.Type == EMaterialParameterType::Texture2D)
            {
                RTexture2D* Texture = Parameter.Texture.Load<RTexture2D>(OutError);
                if (!Texture)
                    return false;

                // Device-bound resources are owned by the Engine lifecycle.
                // Their CPU source pixels remain serialized in the asset.
                if (!Engine
                    || !Engine->InitializeTextureAssetResource(*Texture))
                {
                    return SetError(OutError,
                        "A texture parameter requires an initialized rendering engine and valid source pixels.");
                }

                OutMaterial.SetTexture(
                    Parameter.Name, Texture->GetTextureResourceOwner());
                continue;
            }

            if (!OutMaterial.SetUniformData(
                    Parameter.Name, Parameter.Type,
                    Parameter.Data.GetData(),
                    static_cast<uint32_t>(Parameter.Data.Num()),
                    Parameter.Count))
            {
                if (OutError)
                    *OutError = FString("An authored material parameter has an invalid type or payload.");
                return false;
            }
        }
        return true;
    }

    bool ResolveRecursive(
        RMaterialInterface* Material,
        REngine* Engine,
        FMaterial& OutMaterial,
        TArray<uint64_t>& Visited,
        uint32_t Depth,
        FString* OutError)
    {
        if (!Material || Depth >= 32
            || Visited.Contains(Material->GetUniqueID()))
            return SetError(OutError,
                "The material parent chain is null, cyclic, or exceeds the maximum depth.");

        Visited.Add(Material->GetUniqueID());

        if (RMaterialInstance* Instance = Cast<RMaterialInstance>(Material))
        {
            FString ParentError;
            RMaterialInterface* Parent = Instance->LoadParent(&ParentError);
            if (!Parent)
            {
                if (OutError)
                    *OutError = ParentError.IsEmpty()
                        ? FString("A material instance has no valid parent asset.")
                        : ParentError;
                return false;
            }

            if (!ResolveRecursive(
                    Parent, Engine, OutMaterial, Visited, Depth + 1, OutError))
                return false;

            if (!ApplyMaterialParameters(*Instance, Engine, OutMaterial, OutError))
                return false;

            if (Instance->HasPipelineStateOverride())
                OutMaterial.SetPipelineState(Instance->GetPipelineStateOverride());
            return true;
        }

        RMaterial* BaseMaterial = Cast<RMaterial>(Material);
        if (!BaseMaterial)
            return SetError(OutError,
                "The material chain contains an unsupported material asset class.");

        RShader* Shader = BaseMaterial->LoadShader(OutError);
        if (!Shader)
            return false;
        if (!Shader->IsGraphics())
            return SetError(OutError,
                "The material's shader asset does not describe a graphics program.");

        FShaderProgramSourceDesc Source;
        const FString AuthoredShaderPath = Shader->GetSourcePath();
        std::string ShaderIdentity(
            AuthoredShaderPath.CStr(),
            static_cast<std::size_t>(AuthoredShaderPath.Len()));
        std::replace(ShaderIdentity.begin(), ShaderIdentity.end(), '\\', '/');

        // RShader source identities are relative to Content/Shaders. Reduce
        // either a project-relative or absolute development path to that stable
        // identity so cooked lookup never depends on the authoring machine.
        constexpr std::string_view ContentShaderPrefix = "Content/Shaders/";
        const std::size_t ContentRootPosition =
            ShaderIdentity.find(ContentShaderPrefix);
        const bool bHasContentShaderRoot =
            ContentRootPosition != std::string::npos;
        if (bHasContentShaderRoot)
            ShaderIdentity.erase(
                0, ContentRootPosition + ContentShaderPrefix.size());

        const FString ProjectDirectory =
            FConfigSystem::Get().GetProjectDirectory();
        const bool bAbsoluteSourcePath =
            !ShaderIdentity.empty()
            && (ShaderIdentity.front() == '/'
                || (ShaderIdentity.size() > 2
                    && std::isalpha(static_cast<unsigned char>(ShaderIdentity[0]))
                    && ShaderIdentity[1] == ':'));

        FString ResolvedShaderPath;
        if (!ProjectDirectory.IsEmpty()
            && (!bAbsoluteSourcePath || bHasContentShaderRoot))
        {
            const FString ShaderDirectory = FPaths::Combine(
                FPaths::Combine(ProjectDirectory, FString("Content")),
                FString("Shaders"));
            ResolvedShaderPath = FPaths::Combine(
                ShaderDirectory, FString(ShaderIdentity.c_str()));
            Source.WorkingDirectory = ProjectDirectory;
            Source.IncludeDirectories.Add(ShaderDirectory);
        }
        else
        {
            ResolvedShaderPath = AuthoredShaderPath;
        }

        Source.VertexSourcePath = ResolvedShaderPath;
        Source.FragmentSourcePath = ResolvedShaderPath;
        Source.ShaderSourceIdentity = FString(ShaderIdentity.c_str());
        Source.VertexEntryPoint = Shader->GetVertexEntryPoint();
        Source.FragmentEntryPoint = Shader->GetFragmentEntryPoint();
        Source.DebugName = AuthoredShaderPath;

        OutMaterial.SetShaderSource(Source);
        OutMaterial.SetPipelineState(BaseMaterial->GetPipelineState());
        return ApplyMaterialParameters(*BaseMaterial, Engine, OutMaterial, OutError);
    }
}

bool FMaterialResolver::Resolve(
    RMaterialInterface* Material,
    REngine* Engine,
    FMaterial& OutMaterial,
    FString* OutError)
{
    FThreadContext::CheckGameThread("FMaterialResolver::Resolve");
    if (OutError)
        OutError->Empty();

    OutMaterial = FMaterial();
    if (!Material)
        return true;

    TArray<TSharedObjectPtr<RAsset>> DependencyPins;
    if (!FAssetManager::Get().LoadDependencyClosure(
            Material, DependencyPins, OutError))
        return false;

    TArray<uint64_t> Visited;
    if (!ResolveRecursive(Material, Engine, OutMaterial, Visited, 0, OutError))
    {
        OutMaterial = FMaterial();
        return false;
    }
    return true;
}
