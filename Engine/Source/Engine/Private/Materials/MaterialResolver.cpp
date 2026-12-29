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
    struct FResolvedMaterialCacheEntry
    {
        const REngine* Engine = nullptr;
        const FRenderDevice* Device = nullptr;
        uint64_t MaterialId = 0;
        TWeakPtr<const FMaterial> Snapshot;
    };

    // Material resolution runs on the Game Thread. Weak entries canonicalize
    // snapshots shared by components without extending material/texture lifetime.
    TArray<FResolvedMaterialCacheEntry> ResolvedMaterialCache;
    uint64_t MaterialResolveCallCount = 0;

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
    TSharedPtr<const FMaterial>& OutMaterial,
    FString* OutError)
{
    FThreadContext::CheckGameThread("FMaterialResolver::Resolve");
    if (OutError)
        OutError->Empty();
    OutMaterial.Reset();

    if (!Material)
        return true;

    TArray<TSharedObjectPtr<RAsset>> DependencyPins;
    if (!FAssetManager::Get().LoadDependencyClosure(
            Material, DependencyPins, OutError))
    {
        return false;
    }

    FMaterial Candidate;
    TArray<uint64_t> Visited;
    if (!ResolveRecursive(Material, Engine, Candidate, Visited, 0, OutError))
        return false;

    const FRenderDevice* Device = Engine ? Engine->GetRenderDevice() : nullptr;
    const uint64_t MaterialId = Material->GetUniqueID();

    // The cache is only accessed by the Game Thread. Prune dead weak entries
    // periodically so transient material instances do not grow it indefinitely.
    if ((++MaterialResolveCallCount & 0x7fu) == 0)
    {
        for (int32_t Index = ResolvedMaterialCache.Num() - 1; Index >= 0; --Index)
        {
            if (!ResolvedMaterialCache[Index].Snapshot.IsValid())
                ResolvedMaterialCache.RemoveAtSwap(Index);
        }
    }

    for (FResolvedMaterialCacheEntry& Entry : ResolvedMaterialCache)
    {
        if (Entry.Engine != Engine || Entry.Device != Device
            || Entry.MaterialId != MaterialId)
        {
            continue;
        }

        TSharedPtr<const FMaterial> Existing = Entry.Snapshot.Lock();
        if (Existing.IsValid() && Existing->HasSameSnapshot(Candidate))
        {
            OutMaterial = eastl::move(Existing);
            return true;
        }

        // The authored material or one of its dependencies changed. Replace
        // only this root's weak canonical entry with the newly resolved snapshot.
        TSharedPtr<FMaterial> MutableReplacement =
            MakeShared<FMaterial>(eastl::move(Candidate));
        TSharedPtr<const FMaterial> Replacement(MutableReplacement);
        Entry.Snapshot = TWeakPtr<const FMaterial>(Replacement);
        OutMaterial = eastl::move(Replacement);
        return true;
    }

    TSharedPtr<FMaterial> MutableSnapshot =
        MakeShared<FMaterial>(eastl::move(Candidate));
    if (!MutableSnapshot.IsValid())
    {
        if (OutError)
            *OutError = FString("Could not allocate the resolved material snapshot.");
        return false;
    }

    TSharedPtr<const FMaterial> Snapshot(MutableSnapshot);
    FResolvedMaterialCacheEntry& Entry = ResolvedMaterialCache.Emplace();
    Entry.Engine = Engine;
    Entry.Device = Device;
    Entry.MaterialId = MaterialId;
    Entry.Snapshot = TWeakPtr<const FMaterial>(Snapshot);
    OutMaterial = eastl::move(Snapshot);
    return true;
}

bool FMaterialResolver::Resolve(
    RMaterialInterface* Material,
    REngine* Engine,
    FMaterial& OutMaterial,
    FString* OutError)
{
    TSharedPtr<const FMaterial> Snapshot;
    if (!Resolve(Material, Engine, Snapshot, OutError))
    {
        OutMaterial = FMaterial();
        return false;
    }

    OutMaterial = Snapshot.IsValid() ? *Snapshot : FMaterial();
    return true;
}
