#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/PrimitiveMeshLibrary.h"
#include "Engine/WorldPackage.h"
#include "Surface/EngineSurfaceResourceProvider.h"
#include "Object/ObjectSerialization.h"
#include "Serialization.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/World.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"
#include "SurfaceCore.h"
#include "Core.h"
#include "Config/ConfigSystem.h"
#include "AssetManager.h"
#include "Misc/ContentStore.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"

#include "Modules/ModuleManager.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Async/ThreadContext.h"
#include "GameFramework/Components/PrimitiveComponent.h"
#include "GameFramework/Components/LightComponent.h"
#include "Engine/SceneViewportManager.h"
#include "Renderer/Scene.h"
#include "Renderer/RendererSceneManager.h"

#include <algorithm>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

Engine_API RWorld* GWorld = nullptr;

struct FEngineFrameTimingSample
{
    bool bCollectStats = false;
    double EnqueuedAtSeconds = 0.0;
    FEngineFrameTiming Timing;
};

struct FRenderFrameState
{
    static constexpr uint32_t MaxFramesInFlight = 2;

    std::mutex Mutex;
    std::condition_variable FrameSlotAvailable;
    uint32_t FramesInFlight = 0;
    bool bAcceptingFrames = true;

    // Mutated only on the Game Thread and submitted as one ordered batch per frame.
    TArray<FRenderThread::FCommand> PendingSceneUpdates;

    // Completed-frame timing window. Render completion, rather than Game Thread
    // submission, defines the reported render throughput.
    uint32_t StatsFrameCount = 0;
    uint32_t StatsCompletionIntervalCount = 0;
    FEngineFrameTiming StatsAccumulated;
    FEngineFrameTiming StatsMaximum;
    double StatsAccumulatedCompletionIntervalMs = 0.0;
    double LastCompletionTimeSeconds = 0.0;
    FEngineFrameMetrics LatestMetrics;
    bool bHasLatestMetrics = false;
};

namespace
{
    void AccumulateFrameTiming(FEngineFrameTiming& Total, const FEngineFrameTiming& Sample)
    {
        Total.ApplicationPumpMilliseconds += Sample.ApplicationPumpMilliseconds;
        Total.GameplayTickMilliseconds += Sample.GameplayTickMilliseconds;
        Total.PrepareRenderMilliseconds += Sample.PrepareRenderMilliseconds;
        Total.GameFrameSubmissionMilliseconds += Sample.GameFrameSubmissionMilliseconds;
        Total.RenderQueueWaitMilliseconds += Sample.RenderQueueWaitMilliseconds;
        Total.RenderThreadWorkMilliseconds += Sample.RenderThreadWorkMilliseconds;
        Total.SceneViewportRenderMilliseconds += Sample.SceneViewportRenderMilliseconds;
        Total.SurfaceRenderMilliseconds += Sample.SurfaceRenderMilliseconds;
        Total.ResourceRetirementMilliseconds += Sample.ResourceRetirementMilliseconds;
        Total.RenderFrameLatencyMilliseconds += Sample.RenderFrameLatencyMilliseconds;
    }

    void UpdateMaximumFrameTiming(FEngineFrameTiming& Maximum, const FEngineFrameTiming& Sample)
    {
        Maximum.ApplicationPumpMilliseconds = std::max(Maximum.ApplicationPumpMilliseconds, Sample.ApplicationPumpMilliseconds);
        Maximum.GameplayTickMilliseconds = std::max(Maximum.GameplayTickMilliseconds, Sample.GameplayTickMilliseconds);
        Maximum.PrepareRenderMilliseconds = std::max(Maximum.PrepareRenderMilliseconds, Sample.PrepareRenderMilliseconds);
        Maximum.GameFrameSubmissionMilliseconds = std::max(Maximum.GameFrameSubmissionMilliseconds, Sample.GameFrameSubmissionMilliseconds);
        Maximum.RenderQueueWaitMilliseconds = std::max(Maximum.RenderQueueWaitMilliseconds, Sample.RenderQueueWaitMilliseconds);
        Maximum.RenderThreadWorkMilliseconds = std::max(Maximum.RenderThreadWorkMilliseconds, Sample.RenderThreadWorkMilliseconds);
        Maximum.SceneViewportRenderMilliseconds = std::max(Maximum.SceneViewportRenderMilliseconds, Sample.SceneViewportRenderMilliseconds);
        Maximum.SurfaceRenderMilliseconds = std::max(Maximum.SurfaceRenderMilliseconds, Sample.SurfaceRenderMilliseconds);
        Maximum.ResourceRetirementMilliseconds = std::max(Maximum.ResourceRetirementMilliseconds, Sample.ResourceRetirementMilliseconds);
        Maximum.RenderFrameLatencyMilliseconds = std::max(Maximum.RenderFrameLatencyMilliseconds, Sample.RenderFrameLatencyMilliseconds);
    }

    FEngineFrameTiming DivideFrameTiming(const FEngineFrameTiming& Total, double Divisor)
    {
        FEngineFrameTiming Average;
        Average.ApplicationPumpMilliseconds = Total.ApplicationPumpMilliseconds / Divisor;
        Average.GameplayTickMilliseconds = Total.GameplayTickMilliseconds / Divisor;
        Average.PrepareRenderMilliseconds = Total.PrepareRenderMilliseconds / Divisor;
        Average.GameFrameSubmissionMilliseconds = Total.GameFrameSubmissionMilliseconds / Divisor;
        Average.RenderQueueWaitMilliseconds = Total.RenderQueueWaitMilliseconds / Divisor;
        Average.RenderThreadWorkMilliseconds = Total.RenderThreadWorkMilliseconds / Divisor;
        Average.SceneViewportRenderMilliseconds = Total.SceneViewportRenderMilliseconds / Divisor;
        Average.SurfaceRenderMilliseconds = Total.SurfaceRenderMilliseconds / Divisor;
        Average.ResourceRetirementMilliseconds = Total.ResourceRetirementMilliseconds / Divisor;
        Average.RenderFrameLatencyMilliseconds = Total.RenderFrameLatencyMilliseconds / Divisor;
        return Average;
    }

    FScenePrimitive MakeScenePrimitive(const FPrimitiveComponentRenderData& Data)
    {
        FScenePrimitive Primitive;
        Primitive.VertexBuffer = Data.VertexBuffer;
        Primitive.IndexBuffer = Data.IndexBuffer;
        Primitive.IndirectArguments = Data.IndirectArguments;
        Primitive.TileBounds = Data.TileBounds;
        Primitive.TileCommandSource = Data.TileCommandSource;
        Primitive.TileVisibilityProgram = Data.TileVisibilityProgram;
        Primitive.IndirectDrawCount = Data.IndirectDrawCount;

        // Carry the complete resolved, backend-neutral material snapshot across
        // the Game-to-Render boundary. Reconstructing only its shader source here
        // would silently drop named uniforms, texture references and overrides.
        Primitive.Material = Data.ResolvedMaterial;
        const bool bHasResolvedMaterial = Data.ResolvedMaterial.IsValid()
            && (Data.ResolvedMaterial->GetShaderSource().IsGraphics()
                || Data.ResolvedMaterial->GetProgram().IsValid());
        Primitive.Program = bHasResolvedMaterial
            ? TSharedPtr<FShaderProgram>()
            : Data.Program;
        // The material already owns its shader description. Keep the legacy
        // field only for primitives that use the pre-material program path.
        if (!bHasResolvedMaterial)
            Primitive.ShaderSource = Data.ShaderSource;
        Primitive.ViewProjectionUniformOverride = Data.ViewProjectionUniformOverride;
        Primitive.WorldTransformUniform = Data.WorldTransformUniform;
        if (Data.BaseColorSampler.IsValid() && Data.BaseColorTexture.IsValid())
        {
            FDrawTextureBinding Binding;
            Binding.Stage = 0;
            Binding.SamplerUniform = Data.BaseColorSampler;
            Binding.Texture = Data.BaseColorTexture;
            Primitive.TextureBindings.Add(Binding);
        }
        Primitive.PipelineState = bHasResolvedMaterial
            ? Data.ResolvedMaterial->GetPipelineState()
            : Data.PipelineState;
        Primitive.Transform = Data.WorldTransform;
        Primitive.VertexCount = Data.VertexCount;
        Primitive.IndexCount = Data.IndexCount;
        Primitive.FirstVertex = Data.FirstVertex;
        Primitive.FirstIndex = Data.FirstIndex;
        Primitive.VertexOffset = Data.VertexOffset;
        const FVector3f LocalBoundsCenter(
            Data.BoundsCenter[0], Data.BoundsCenter[1], Data.BoundsCenter[2]);
        const FVector3f WorldBoundsCenter =
            Data.WorldTransform.TransformPosition(LocalBoundsCenter);
        Primitive.BoundsCenter[0] = WorldBoundsCenter.X;
        Primitive.BoundsCenter[1] = WorldBoundsCenter.Y;
        Primitive.BoundsCenter[2] = WorldBoundsCenter.Z;
        Primitive.BoundsRadius =
            Data.BoundsRadius * Data.WorldTransform.GetMaximumAxisScale();
        Primitive.VisibilityMask = Data.VisibilityMask;
        Primitive.bHasBounds = Data.bHasBounds;
        Primitive.bVisible = Data.bVisible;
        return Primitive;
    }

    FSceneLight MakeSceneLight(const FLightComponentRenderData& Data)
    {
        FSceneLight Light;
        Light.Type = Data.Type == ELightComponentType::Point
            ? ESceneLightType::Point : ESceneLightType::Directional;
        Light.Position = Data.Position;
        Light.Direction = Data.Direction.GetSafeNormal();
        Light.Color = Data.Color;
        Light.Intensity = Data.Intensity;
        Light.Radius = Data.Radius;
        Light.bEnabled = Data.bEnabled;
        return Light;
    }

    template <typename Functor>
    FRenderThread::FCommand MakeRenderThreadCommand(Functor&& InCommand)
    {
        FRenderThread::FCommand Command;
        Command.BindLambda(eastl::forward<Functor>(InCommand));
        return Command;
    }
}

REngine::REngine()
    : Subsystems(this)
{
    RenderFrameState = MakeUnique<FRenderFrameState>();
    PrimitiveMeshes = MakeUnique<FPrimitiveMeshLibrary>(*this);
}

REngine::~REngine() = default;

RWorld* REngine::GetWorld() const
{
    return ActiveWorldContextIndex >= 0 &&
        ActiveWorldContextIndex < WorldContexts.Num()
        ? WorldContexts[ActiveWorldContextIndex].World
        : nullptr;
}

bool REngine::GetLatestFrameMetrics(FEngineFrameMetrics& OutMetrics) const
{
    if (!RenderFrameState.IsValid())
        return false;

    std::lock_guard<std::mutex> Lock(RenderFrameState->Mutex);
    if (!RenderFrameState->bHasLatestMetrics)
        return false;

    OutMetrics = RenderFrameState->LatestMetrics;
    return true;
}

RWorld* REngine::CreateWorld(EWorldContextType Type, RGameInstance* InGameInstance)
{
    RWorld* NewWorld = NewObject<RWorld>(this);
    if (!NewWorld)
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create a world.");
        return nullptr;
    }

    if (!RegisterWorldContext(NewWorld, Type, InGameInstance, FString(), false))
    {
        Destroy(NewWorld);
        return nullptr;
    }
    return NewWorld;
}

bool REngine::RegisterWorldContext(
    RWorld* World,
    EWorldContextType Type,
    RGameInstance* InGameInstance,
    const FString& PackagePath,
    bool bRebuildRuntimeState)
{
    if (!World || World->GetOuter() != this)
        return false;

    if (RendererScenes.IsValid() && !CreateRendererScene(World->GetUniqueID()))
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Failed to create a Renderer scene for World '{}'.",
            PackagePath.CStr());
        return false;
    }

    World->SetGameInstance(InGameInstance);
    World->SetRuntimeContextReady(true);
    World->InitializeSubsystems();
    if (bRebuildRuntimeState && !World->RebuildRuntimeStateAfterLoad())
    {
        World->DeinitializeSubsystems();

        // Component OnUnregister callbacks must run while the renderer scene still
        // exists. Destroy children first, then retire the now-empty scene.
        World->DestroyChildren();
        World->SetRuntimeContextReady(false);
        DestroyRendererScene(World->GetUniqueID());
        return false;
    }

    FWorldContext Context;
    Context.World = World;
    Context.GameInstance = InGameInstance;
    Context.Type = Type;
    Context.PackagePath = PackagePath;
    WorldContexts.Add(Context);

    if (ActiveWorldContextIndex < 0)
        SetActiveWorld(World);

    OnWorldLoaded.Broadcast(World, Type);
    if (bHasStarted &&
        (Type == EWorldContextType::Game ||
         Type == EWorldContextType::PlayInEditor))
        World->BeginPlay();
    return true;
}

RWorld* REngine::LoadWorldPackage(
    const FString& PackagePath,
    EWorldContextType Type,
    RGameInstance* InGameInstance,
    FString* OutError)
{
    return FWorldPackageManager::LoadWorld(
        *this, PackagePath, Type, InGameInstance, OutError);
}

RWorld* REngine::DuplicateWorld(
    RWorld* SourceWorld,
    EWorldContextType Type,
    RGameInstance* InGameInstance,
    FString* OutError)
{
    FThreadContext::CheckGameThread("REngine::DuplicateWorld");
    if (OutError)
        OutError->Empty();

    bool bSourceIsRegistered = false;
    for (const FWorldContext& Context : WorldContexts)
        bSourceIsRegistered = bSourceIsRegistered || Context.World == SourceWorld;
    if (!SourceWorld || !bSourceIsRegistered)
    {
        if (OutError)
            *OutError = FString("The source World must be registered with this Engine.");
        return nullptr;
    }

    TArray<uint8_t> GraphBytes;
    FMemoryWriter Writer(GraphBytes);
    Writer.SetPurpose(EArchivePurpose::Duplicate);
    if (!SaveObjectGraph(Writer, SourceWorld) || Writer.IsError())
    {
        if (OutError)
            *OutError = FString(
                "The source World object graph could not be serialized for duplication.");
        return nullptr;
    }

    const FClassInfo* WorldClass =
        FObjectRegistry::Get().FindClass(RWorld::StaticClassName());
    if (!WorldClass)
    {
        if (OutError)
            *OutError = FString("The World class is not registered.");
        return nullptr;
    }

    FMemoryReader Reader(GraphBytes);
    RObject* DuplicateRoot = nullptr;
    const bool bDuplicated = DuplicateObjectGraph(
        Reader, DuplicateRoot, this, WorldClass, WorldClass);
    if (!bDuplicated || Reader.IsError() || !Reader.IsAtEnd())
    {
        if (DuplicateRoot &&
            FObjectRegistry::Get().IsRegisteredInstance(DuplicateRoot))
            Destroy(DuplicateRoot);
        if (OutError)
            *OutError = FString(
                "The World graph could not be duplicated with fresh object identities.");
        return nullptr;
    }

    RWorld* DuplicatedWorld = Cast<RWorld>(DuplicateRoot);
    if (!DuplicatedWorld ||
        !RegisterWorldContext(DuplicatedWorld, Type, InGameInstance, FString(), true))
    {
        if (DuplicatedWorld)
            Destroy(DuplicatedWorld);
        else if (DuplicateRoot)
            Destroy(DuplicateRoot);

        if (OutError)
            *OutError = FString(
                "The duplicated World could not initialize its runtime context.");
        return nullptr;
    }

    return DuplicatedWorld;
}

bool REngine::SaveWorldPackage(RWorld* World, FString* OutError)
{
    if (!World)
    {
        if (OutError)
            *OutError = FString("A World must be supplied for saving.");
        return false;
    }

    for (const FWorldContext& Context : WorldContexts)
    {
        if (Context.World == World)
        {
            if (Context.PackagePath.IsEmpty())
            {
                if (OutError)
                    *OutError = FString("The World has no package path. Supply one on its first save.");
                return false;
            }
            return SaveWorldPackage(World, Context.PackagePath, OutError);
        }
    }

    if (OutError)
        *OutError = FString("The World is not registered with this Engine.");
    return false;
}

bool REngine::SaveWorldPackage(
    RWorld* World,
    const FString& PackagePath,
    FString* OutError)
{
    if (!World)
    {
        if (OutError)
            *OutError = FString("A World must be supplied for saving.");
        return false;
    }

    if (!FWorldPackageManager::SaveWorld(*this, *World, PackagePath, OutError))
        return false;

    for (FWorldContext& Context : WorldContexts)
        if (Context.World == World)
        {
            Context.PackagePath = PackagePath;
            return true;
        }
    return false;
}

bool REngine::DestroyWorld(RWorld* InWorld)
{
    if (!InWorld)
        return false;

    int32_t FoundIndex = -1;
    for (int32_t Index = 0; Index < WorldContexts.Num(); ++Index)
        if (WorldContexts[Index].World == InWorld)
        {
            FoundIndex = Index;
            break;
        }

    if (FoundIndex < 0)
        return false;

    const EWorldContextType ContextType = WorldContexts[FoundIndex].Type;

    if (ActiveWorldContextIndex == FoundIndex)
    {
        RWorld* ReplacementWorld = nullptr;
        for (int32_t Index = 0; Index < WorldContexts.Num(); ++Index)
            if (Index != FoundIndex && WorldContexts[Index].World)
            {
                ReplacementWorld = WorldContexts[Index].World;
                break;
            }

        if (ReplacementWorld)
        {
            SetActiveWorld(ReplacementWorld);
        }
        else
        {
            ActiveWorldContextIndex = -1;
            GWorld = nullptr;
            OnActiveWorldChanged.Broadcast(InWorld, nullptr);
        }
    }

    OnWorldUnloaded.Broadcast(InWorld, ContextType);
    InWorld->DeinitializeSubsystems();
    const uint64_t SceneId = InWorld->GetUniqueID();
    Destroy(InWorld);
    DestroyRendererScene(SceneId);
    WorldContexts.RemoveAt(FoundIndex);

    if (ActiveWorldContextIndex > FoundIndex)
        --ActiveWorldContextIndex;
    return true;
}

bool REngine::SetActiveWorld(RWorld* InWorld)
{
    for (int32_t Index = 0; Index < WorldContexts.Num(); ++Index)
        if (WorldContexts[Index].World == InWorld)
        {
            RWorld* PreviousWorld = GetWorld();
            if (PreviousWorld == InWorld)
                return true;

            ActiveWorldContextIndex = Index;
            GWorld = InWorld;
            OnActiveWorldChanged.Broadcast(PreviousWorld, InWorld);
            return true;
        }
    return false;
}

void REngine::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
}

void REngine::Init()
{
    const FString ProjectDirectory = FConfigSystem::Get().GetProjectDirectory();
    if (ProjectDirectory.IsEmpty())
    {
        TELOS_LOG(LogCore, Error, "[Engine] The project directory is not configured.");
        RequestExit();
        return;
    }

    const FString ContentDirectory =
        FPaths::Combine(ProjectDirectory, FString("Content"));
    FString ContentError;
    if (!FContentStore::Get().Initialize(ContentDirectory, &ContentError))
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Could not initialize project content at '{}': {}",
            ContentDirectory.CStr(), ContentError.CStr());
        RequestExit();
        return;
    }
    TELOS_LOG(LogCore, Info,
        "[Engine] Project content mode: {} ('{}').",
        FContentStore::Get().IsPackaged() ? "Packaged" : "Development",
        ContentDirectory.CStr());

    RenderThread = MakeUnique<FRenderThread>();
    if (!RenderThread->Start())
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to start the dedicated Render Thread.");
        RenderThread.Reset();
        RequestExit();
        return;
    }

    FSurfaceApplication::Create();

    FRenderDeviceDesc DeviceDesc;
    DeviceDesc.GraphicsAPI = GetGraphicsAPI();
    DeviceDesc.bEnableDebug = GetEnableRHIValidation();
    DeviceDesc.bVSync = GetVSync();

    RenderDevice = MakeUnique<FRenderDevice>();
    if (!RenderDevice->Initialize(DeviceDesc))
    {
        TELOS_LOG(LogCore, Error, "[Engine] RenderCore could not initialize a rendering device.");
    }
    else if (RenderThread.IsValid())
    {
        bool bRendererInitialized = false;
        RenderThread->ExecuteSync([this, &bRendererInitialized]()
        {
            RendererScenes = MakeUnique<FRendererSceneManager>();
            bRendererInitialized = RendererScenes->Initialize(*RenderDevice);
        });
        if (!bRendererInitialized)
            TELOS_LOG(LogCore, Error, "[Engine] Renderer scene manager initialization failed.");
    }

    const TArray<IShaderProgramFactory*> ShaderProviders =
        FModuleManager::Get().GetModularFeatures<IShaderProgramFactory>();
    ShaderProgramFactory = ShaderProviders.IsEmpty()
        ? nullptr
        : ShaderProviders[0];
    if (!ShaderProgramFactory)
        TELOS_LOG(LogCore, Error, "[Engine] No shader-program provider is registered.");

    FSurfaceApplication::Get().Initialize(
        RenderDevice.Get(),
        ShaderProgramFactory,
        [this](std::function<void()> Command)
        {
            return ExecuteRenderThreadCommand(
                [Command = eastl::move(Command)]() mutable
                {
                    if (Command)
                        Command();
                });
        });
    SceneViewportManager = MakeShared<FSceneViewportManager>();

    // Mount the project's content package before worlds and game systems
    // begin resolving authored assets. Config owns project-root discovery, so
    // this works for source-project and staged executable layouts alike.
    {
        if (!FAssetManager::Get().IsPackageMounted(FAssetManager::ProjectContentPackagePath))
        {
            FString AssetMountError;
            if (FAssetManager::Get().MountPackage(
                    FAssetManager::ProjectContentPackagePath, ContentDirectory, &AssetMountError))
            {
                bOwnsProjectContentPackageMount = true;
            }
            else
            {
                TELOS_LOG(LogCore, Warning,
                    "[Engine] Could not mount project content at '{}': {}",
                    ContentDirectory.CStr(), AssetMountError.CStr());
            }
        }

        SurfaceResourceProvider =
            MakeUnique<FEngineSurfaceResourceProvider>(ContentDirectory);
        if (SurfaceResourceProvider)
        {
            // Keep the provider installed even when its content mount is invalid.
            // Its failed lookups must not enable SurfaceCore's standalone filesystem
            // fallback and bypass the project's resource namespace.
            if (FSurfaceRuntime* Runtime = FSurfaceApplication::Get().GetSurfaceRuntime())
            {
                Runtime->SetResourceProvider(SurfaceResourceProvider.Get());
            }
            else
            {
                TELOS_LOG(LogCore, Warning,
                    "[Engine] The Surface content runtime is unavailable; project UI resources cannot be loaded.");
            }

            if (!SurfaceResourceProvider->IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[Engine] Could not initialize the project Surface resource provider for '{}'; Surface resources will be unavailable.",
                    ContentDirectory.CStr());
            }
            else if (FSurfaceRuntime* Runtime = FSurfaceApplication::Get().GetSurfaceRuntime())
            {
                const bool bLoadedRegular = Runtime->LoadFontFace(
                    "/Engine/Fonts/JetBrainsMono/JetBrainsMono-Regular.ttf");
                const bool bLoadedBold = Runtime->LoadFontFace(
                    "/Engine/Fonts/JetBrainsMono/JetBrainsMono-Bold.ttf");
                if (!bLoadedRegular || !bLoadedBold)
                {
                    TELOS_LOG(LogCore, Warning,
                        "[Engine] JetBrains Mono could not be fully loaded; Surface documents may need to provide another font.");
                }
                else
                {
                    TELOS_LOG(LogCore, Info,
                        "[Engine] Loaded the bundled JetBrains Mono UI font family.");
                }
            }
        }
    }

    Subsystems.Initialize();

    GameInstance = NewObject<RGameInstance>(this);
    if (!GameInstance)
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the game instance.");
        return;
    }
    GameInstance->InitializeSubsystems();

    CreateWorld(EWorldContextType::Game, GameInstance);
}

bool REngine::ExecuteRenderThreadCommand(FRenderThread::FCommand Command)
{
    return Command.IsBound() && RenderThread.IsValid() && RenderThread->IsRunning()
        && RenderThread->ExecuteSync(eastl::move(Command));
}

void REngine::Start()
{
    bHasStarted = true;
    for (const FWorldContext& Context : WorldContexts)
        if (Context.World &&
            (Context.Type == EWorldContextType::Game ||
             Context.Type == EWorldContextType::PlayInEditor))
            Context.World->BeginPlay();
}

bool REngine::InitializeTextureAssetResource(RTexture2D& Texture)
{
    FThreadContext::CheckGameThread("REngine::InitializeTextureAssetResource");
    if (!RenderDevice.IsValid() || !RenderDevice->IsInitialized())
        return false;
    if (!Texture.InitializeResource(*RenderDevice))
        return false;

    bool bAlreadyTracked = false;
    for (const TSharedObjectPtr<RAsset>& Existing : InitializedTextureAssets)
        bAlreadyTracked = bAlreadyTracked || Existing.GetUniqueID() == Texture.GetUniqueID();
    if (!bAlreadyTracked)
    {
        TSharedObjectPtr<RAsset> Pin(&Texture);
        if (!Pin.IsValid())
        {
            Texture.ReleaseResource();
            return false;
        }
        InitializedTextureAssets.Add(eastl::move(Pin));
    }
    return true;
}

void REngine::ReleaseTextureAssetResources()
{
    FThreadContext::CheckGameThread("REngine::ReleaseTextureAssetResources");
    for (TSharedObjectPtr<RAsset>& Asset : InitializedTextureAssets)
    {
        if (RTexture2D* Texture = Cast<RTexture2D>(Asset.Get()))
            Texture->ReleaseResource();
    }
    // Releasing the pins after the derived resources prevents asset unload
    // while renderer snapshots or the Engine still own the GPU resource.
    InitializedTextureAssets.Empty();
}

FPrimitiveMeshLibrary& REngine::GetPrimitiveMeshes()
{
    FThreadContext::CheckGameThread("REngine::GetPrimitiveMeshes");
    if (!PrimitiveMeshes)
        PrimitiveMeshes = MakeUnique<FPrimitiveMeshLibrary>(*this);
    return *PrimitiveMeshes;
}

bool REngine::InitializeStaticMeshAssetResource(RStaticMesh& Mesh)
{
    FThreadContext::CheckGameThread("REngine::InitializeStaticMeshAssetResource");
    if (!RenderDevice.IsValid() || !RenderDevice->IsInitialized()
        || !Mesh.InitializeResources(*RenderDevice))
        return false;

    bool bAlreadyTracked = false;
    for (const TSharedObjectPtr<RAsset>& Existing : InitializedStaticMeshAssets)
        bAlreadyTracked = bAlreadyTracked || Existing.GetUniqueID() == Mesh.GetUniqueID();
    if (!bAlreadyTracked)
    {
        TSharedObjectPtr<RAsset> Pin(&Mesh);
        if (!Pin.IsValid())
        {
            Mesh.ReleaseResources();
            return false;
        }
        InitializedStaticMeshAssets.Add(eastl::move(Pin));
    }
    return true;
}

void REngine::ReleaseStaticMeshAssetResources()
{
    FThreadContext::CheckGameThread("REngine::ReleaseStaticMeshAssetResources");
    for (TSharedObjectPtr<RAsset>& Asset : InitializedStaticMeshAssets)
    {
        if (RStaticMesh* Mesh = Cast<RStaticMesh>(Asset.Get()))
            Mesh->ReleaseResources();
    }
    InitializedStaticMeshAssets.Empty();
}

void REngine::Shutdown()
{
    if (RenderFrameState.IsValid())
    {
        {
            std::lock_guard<std::mutex> Lock(RenderFrameState->Mutex);
            RenderFrameState->bAcceptingFrames = false;
        }
        RenderFrameState->FrameSlotAvailable.notify_all();
    }

    // Scene updates and frame snapshots own references to renderer resources.
    // Drain them before releasing any viewport, scene manager, or device state.
    FlushPendingSceneUpdates();
    if (RenderThread.IsValid() && RenderThread->IsRunning())
        RenderThread->Flush();

    // Release scene viewports and their Surface layers before worlds and the
    // render device are torn down.
    SceneViewportManager.Reset();

    while (!WorldContexts.IsEmpty())
        DestroyWorld(WorldContexts[WorldContexts.Num() - 1].World);

    if (GameInstance)
        GameInstance->DeinitializeSubsystems();
    Subsystems.Deinitialize();

    if (GameInstance)
    {
        Destroy(GameInstance);
        GameInstance = nullptr;
    }

    GWorld = nullptr;
    ActiveWorldContextIndex = -1;

    if (RenderThread.IsValid() && RendererScenes.IsValid())
    {
        RenderThread->ExecuteSync([this]()
        {
            if (RendererScenes)
            {
                RendererScenes->Shutdown();
                RendererScenes.Reset();
            }
        });
    }

    FSurfaceApplication::Destroy();
    // The Surface runtime drops its provider reference during shutdown.
    SurfaceResourceProvider.Reset();

    ReleaseStaticMeshAssetResources();
    if (PrimitiveMeshes)
        PrimitiveMeshes->Reset();
    ReleaseTextureAssetResources();

    if (bOwnsProjectContentPackageMount)
    {
        FString UnmountError;
        if (FAssetManager::Get().UnmountPackage(
                FAssetManager::ProjectContentPackagePath, true, &UnmountError))
        {
            bOwnsProjectContentPackageMount = false;
        }
        else
        {
            TELOS_LOG(LogCore, Warning,
                "[Engine] Could not unmount project content package '{}': {}",
                FAssetManager::ProjectContentPackagePath, UnmountError.CStr());
        }
    }

    if (RenderDevice.IsValid())
    {
        RenderDevice->Shutdown();
        RenderDevice.Reset();
    }

    if (RenderThread.IsValid())
    {
        RenderThread->Stop();
        RenderThread.Reset();
    }
    RendererScenes.Reset();
    ShaderProgramFactory = nullptr;
    FContentStore::Get().Shutdown();
}

void REngine::Tick(const FFrameTime& FrameTime)
{
    const bool bCollectRenderStats = GetEnableRenderStats();
    const double FrameStartSeconds =
        bCollectRenderStats ? FPlatformTime::Seconds() : 0.0;
    const auto ElapsedMilliseconds = [](double StartSeconds) -> double
    {
        return (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
    };

    const bool bCanRender = RenderDevice.IsValid() && RenderDevice->IsInitialized()
        && RenderThread.IsValid() && RenderThread->IsRunning();

    // Bound CPU-side frames in flight. This permits Game Thread work to overlap
    // rendering, while preventing an unbounded queue if rendering falls behind.
    if (bCanRender && !WaitForRenderFrameSlot())
        return;

    FSurfaceApplication& Application = FSurfaceApplication::Get();
    double StageStartSeconds =
        bCollectRenderStats ? FPlatformTime::Seconds() : 0.0;
    Application.Tick();

    const double ApplicationPumpMs = bCollectRenderStats
        ? ElapsedMilliseconds(StageStartSeconds) : 0.0;

    StageStartSeconds = bCollectRenderStats ? FPlatformTime::Seconds() : 0.0;
    const float DeltaSeconds = static_cast<float>(FrameTime.DeltaSeconds);
    Subsystems.Tick(DeltaSeconds);
    if (GameInstance)
        GameInstance->TickSubsystems(DeltaSeconds);

    TArray<RWorld*> Worlds;
    for (const FWorldContext& Context : WorldContexts)
        if (Context.World)
            Worlds.Add(Context.World);
    for (RWorld* World : Worlds)
        World->Tick(DeltaSeconds);

    // Surface content observes state produced by this frame's world ticks.
    Application.Update();
    const double GameplayTickMs = bCollectRenderStats
        ? ElapsedMilliseconds(StageStartSeconds) : 0.0;

    if (bCanRender)
    {
        // The Game Thread captures camera state and queues renderer scene mutations.
        // The Render Thread sees neither World objects nor mutable viewport staging.
        StageStartSeconds = bCollectRenderStats ? FPlatformTime::Seconds() : 0.0;
        PrepareRender(FrameTime.TimeSeconds);
        const double PrepareRenderMs = bCollectRenderStats
            ? ElapsedMilliseconds(StageStartSeconds) : 0.0;

        if (!FlushPendingSceneUpdates())
        {
            TELOS_LOG(LogCore, Error,
                "[Engine] Failed to queue pending scene updates; frame rendering was skipped.");
        }
        else
        {
            FRenderThread::FCommand RenderCommand = CreateRenderCommand();
            FEngineFrameTimingSample Metrics;
            Metrics.bCollectStats = bCollectRenderStats;
            Metrics.Timing.ApplicationPumpMilliseconds = ApplicationPumpMs;
            Metrics.Timing.GameplayTickMilliseconds = GameplayTickMs;
            Metrics.Timing.PrepareRenderMilliseconds = PrepareRenderMs;
            Metrics.Timing.GameFrameSubmissionMilliseconds = bCollectRenderStats
                ? ElapsedMilliseconds(FrameStartSeconds) : 0.0;
            Metrics.EnqueuedAtSeconds =
                bCollectRenderStats ? FPlatformTime::Seconds() : 0.0;

            {
                std::lock_guard<std::mutex> Lock(RenderFrameState->Mutex);
                ++RenderFrameState->FramesInFlight;
            }

            FSurfaceApplication* ApplicationPtr = &Application;
            if (!RenderThread->Enqueue(
                [this, RenderCommand = eastl::move(RenderCommand), ApplicationPtr,
                    DeltaSeconds, Metrics]() mutable
            {
                const double RenderThreadStartSeconds =
                    Metrics.bCollectStats ? FPlatformTime::Seconds() : 0.0;

                if (Metrics.bCollectStats)
                {
                    Metrics.Timing.RenderQueueWaitMilliseconds =
                        (RenderThreadStartSeconds - Metrics.EnqueuedAtSeconds) * 1000.0;
                }

                try
                {
                    ApplicationPtr->RenderFrame(
                        DeltaSeconds,
                        [&RenderCommand, &Metrics]()
                        {
                            const double SceneStartSeconds =
                                Metrics.bCollectStats ? FPlatformTime::Seconds() : 0.0;
                            if (RenderCommand.IsBound())
                                RenderCommand.Execute();
                            if (Metrics.bCollectStats)
                            {
                                Metrics.Timing.SceneViewportRenderMilliseconds =
                                    (FPlatformTime::Seconds() - SceneStartSeconds) * 1000.0;
                            }
                        },
                        Metrics.bCollectStats
                            ? &Metrics.Timing.SurfaceRenderMilliseconds : nullptr);

                    const double RetireStartSeconds =
                        Metrics.bCollectStats ? FPlatformTime::Seconds() : 0.0;
                    if (RendererScenes.IsValid())
                        RendererScenes->CollectRetiredResources();
                    if (Metrics.bCollectStats)
                    {
                        Metrics.Timing.ResourceRetirementMilliseconds =
                            (FPlatformTime::Seconds() - RetireStartSeconds) * 1000.0;
                    }
                }
                catch (const std::exception& Error)
                {
                    TELOS_LOG(LogCore, Error,
                        "[Engine] Render frame failed: {}.", Error.what());
                }
                catch (...)
                {
                    TELOS_LOG(LogCore, Error,
                        "[Engine] Render frame failed with an unknown exception.");
                }

                if (Metrics.bCollectStats)
                {
                    const double RenderThreadEndSeconds = FPlatformTime::Seconds();
                    Metrics.Timing.RenderThreadWorkMilliseconds =
                        (RenderThreadEndSeconds - RenderThreadStartSeconds) * 1000.0;
                    Metrics.Timing.RenderFrameLatencyMilliseconds =
                        (RenderThreadEndSeconds - Metrics.EnqueuedAtSeconds) * 1000.0;
                }

                // Release the immutable frame snapshot before signaling a free slot.
                RenderCommand = FRenderThread::FCommand();

                // Always release the in-flight slot, even when rendering raises an exception.
                CompleteRenderFrame(Metrics);
            }))
            {
                TELOS_LOG(LogCore, Error,
                    "[Engine] Failed to dispatch the frame to the Render Thread.");
                Metrics.bCollectStats = false;
                CompleteRenderFrame(Metrics);
            }
        }
    }

    if (Application.IsExitRequested())
        RequestExit();
}

void REngine::RegisterWorldLight(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FLightComponentRenderData& Data)
{
    FThreadContext::CheckGameThread("REngine::RegisterWorldLight");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    const FSceneLight Light = MakeSceneLight(Data);
    RenderFrameState->PendingSceneUpdates.Add(MakeRenderThreadCommand(
        [this, SceneId, ComponentId, Light]()
        {
            if (!RendererScenes
                || !RendererScenes->RegisterLight(SceneId, ComponentId, Light))
            {
                TELOS_LOG(LogCore, Error,
                    "[Engine] Failed to register light component {} in Renderer scene {}.",
                    ComponentId, SceneId);
            }
        }));
}

void REngine::UpdateWorldLight(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FLightComponentRenderData& Data)
{
    FThreadContext::CheckGameThread("REngine::UpdateWorldLight");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    const FSceneLight Light = MakeSceneLight(Data);
    RenderFrameState->PendingSceneUpdates.Add(MakeRenderThreadCommand(
        [this, SceneId, ComponentId, Light]()
        {
            if (RendererScenes)
                RendererScenes->UpdateLight(SceneId, ComponentId, Light);
        }));
}

void REngine::UnregisterWorldLight(uint64_t SceneId, uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("REngine::UnregisterWorldLight");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    RenderFrameState->PendingSceneUpdates.Add(MakeRenderThreadCommand(
        [this, SceneId, ComponentId]()
        {
            if (RendererScenes)
                RendererScenes->UnregisterLight(SceneId, ComponentId);
        }));
}

bool REngine::WaitForRenderFrameSlot()
{
    if (!RenderFrameState.IsValid())
        return false;

    std::unique_lock<std::mutex> Lock(RenderFrameState->Mutex);
    RenderFrameState->FrameSlotAvailable.wait(Lock, [this]()
    {
        return RenderFrameState->FramesInFlight
                < FRenderFrameState::MaxFramesInFlight
            || !RenderFrameState->bAcceptingFrames;
    });
    return RenderFrameState->bAcceptingFrames;
}

bool REngine::FlushPendingSceneUpdates()
{
    if (!RenderFrameState.IsValid()
        || RenderFrameState->PendingSceneUpdates.IsEmpty())
    {
        return true;
    }

    if (!RenderThread.IsValid() || !RenderThread->IsRunning())
        return false;

    TSharedPtr<TArray<FRenderThread::FCommand>> Updates =
        MakeShared<TArray<FRenderThread::FCommand>>();
    *Updates = eastl::move(RenderFrameState->PendingSceneUpdates);
    RenderFrameState->PendingSceneUpdates.Empty();

    if (RenderThread->Enqueue([Updates]()
    {
        for (FRenderThread::FCommand& Update : *Updates)
            if (Update.IsBound())
                Update.Execute();
    }))
    {
        return true;
    }

    RenderFrameState->PendingSceneUpdates = eastl::move(*Updates);
    return false;
}

void REngine::CompleteRenderFrame(const FEngineFrameTimingSample& Metrics)
{
    if (!RenderFrameState.IsValid())
        return;

    FEngineFrameMetrics PublishedMetrics;

    {
        std::lock_guard<std::mutex> Lock(RenderFrameState->Mutex);

        if (Metrics.bCollectStats)
        {
            const double CompletionTimeSeconds = FPlatformTime::Seconds();
            double CompletionIntervalMs = 0.0;
            if (RenderFrameState->LastCompletionTimeSeconds > 0.0)
            {
                CompletionIntervalMs =
                    (CompletionTimeSeconds - RenderFrameState->LastCompletionTimeSeconds) * 1000.0;
                ++RenderFrameState->StatsCompletionIntervalCount;
            }
            RenderFrameState->LastCompletionTimeSeconds = CompletionTimeSeconds;

            AccumulateFrameTiming(RenderFrameState->StatsAccumulated, Metrics.Timing);
            UpdateMaximumFrameTiming(RenderFrameState->StatsMaximum, Metrics.Timing);
            RenderFrameState->StatsAccumulatedCompletionIntervalMs += CompletionIntervalMs;

            if (++RenderFrameState->StatsFrameCount >= 120)
            {
                PublishedMetrics.SampleCount = RenderFrameState->StatsFrameCount;
                const double SampleCount = static_cast<double>(PublishedMetrics.SampleCount);
                PublishedMetrics.Average =
                    DivideFrameTiming(RenderFrameState->StatsAccumulated, SampleCount);
                PublishedMetrics.Maximum = RenderFrameState->StatsMaximum;

                if (RenderFrameState->StatsCompletionIntervalCount > 0)
                {
                    const double AverageIntervalMs =
                        RenderFrameState->StatsAccumulatedCompletionIntervalMs
                        / static_cast<double>(RenderFrameState->StatsCompletionIntervalCount);
                    if (AverageIntervalMs > 0.0)
                        PublishedMetrics.RenderCompletionFramesPerSecond =
                            1000.0 / AverageIntervalMs;
                }

                RenderFrameState->LatestMetrics = PublishedMetrics;
                RenderFrameState->bHasLatestMetrics = true;

                RenderFrameState->StatsFrameCount = 0;
                RenderFrameState->StatsCompletionIntervalCount = 0;
                RenderFrameState->StatsAccumulated = {};
                RenderFrameState->StatsMaximum = {};
                RenderFrameState->StatsAccumulatedCompletionIntervalMs = 0.0;
            }
        }

        if (RenderFrameState->FramesInFlight > 0)
            --RenderFrameState->FramesInFlight;
    }

    RenderFrameState->FrameSlotAvailable.notify_one();

}

void REngine::PrepareRender(double TimeSeconds)
{
    if (SceneViewportManager)
        SceneViewportManager->PrepareRender(TimeSeconds);
}

FRenderThread::FCommand REngine::CreateRenderCommand()
{
    // Move this frame's immutable view data into the command. The next Game Thread
    // PrepareRender may now build another snapshot without touching this one.
    TSharedPtr<FPreparedSceneFrame> PreparedFrame;
    if (SceneViewportManager)
        PreparedFrame = SceneViewportManager->TakePreparedFrame();

    return MakeRenderThreadCommand(
        [ViewportManager = SceneViewportManager,
         RendererScenesPtr = RendererScenes.Get(),
         ShaderPrograms = ShaderProgramFactory,
         PreparedFrame = eastl::move(PreparedFrame)]()
        {
            if (ViewportManager && RendererScenesPtr)
                ViewportManager->RenderPrepared(
                    *RendererScenesPtr, ShaderPrograms, PreparedFrame);
        });
}


bool REngine::CreateRendererScene(uint64_t SceneId)
{
    FThreadContext::CheckGameThread("REngine::CreateRendererScene");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return false;

    if (!FlushPendingSceneUpdates())
        return false;

    bool bCreated = false;
    if (!RenderThread->ExecuteSync([this, SceneId, &bCreated]()
    {
        bCreated = RendererScenes->CreateScene(SceneId);
    }))
        return false;

    return bCreated;
}

void REngine::DestroyRendererScene(uint64_t SceneId)
{
    FThreadContext::CheckGameThread("REngine::DestroyRendererScene");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    if (!FlushPendingSceneUpdates())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Failed to queue scene updates before destroying scene {}.", SceneId);
        return;
    }

    RenderThread->ExecuteSync([this, SceneId]()
    {
        RendererScenes->DestroyScene(SceneId);
    });
}

void REngine::RegisterWorldPrimitive(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FPrimitiveComponentRenderData& Data)
{
    FThreadContext::CheckGameThread("REngine::RegisterWorldPrimitive");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    const FScenePrimitive Primitive = MakeScenePrimitive(Data);
    RenderFrameState->PendingSceneUpdates.Add(MakeRenderThreadCommand(
        [this, SceneId, ComponentId, Primitive]()
        {
            if (!RendererScenes
                || !RendererScenes->RegisterPrimitive(SceneId, ComponentId, Primitive))
            {
                TELOS_LOG(LogCore, Error,
                    "[Engine] Failed to register component {} in Renderer scene {}.",
                    ComponentId, SceneId);
            }
        }));
}

void REngine::UpdateWorldPrimitive(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FPrimitiveComponentRenderData& Data)
{
    FThreadContext::CheckGameThread("REngine::UpdateWorldPrimitive");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    const FScenePrimitive Primitive = MakeScenePrimitive(Data);
    RenderFrameState->PendingSceneUpdates.Add(MakeRenderThreadCommand(
        [this, SceneId, ComponentId, Primitive]()
        {
            if (RendererScenes)
                RendererScenes->UpdatePrimitive(SceneId, ComponentId, Primitive);
        }));
}

void REngine::UpdateWorldPrimitiveTransform(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FPrimitiveComponentRenderData& Data)
{
    FThreadContext::CheckGameThread("REngine::UpdateWorldPrimitiveTransform");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    // Capture only transform and local bounds. Avoid reconstructing or copying
    // material state, shader descriptors, and GPU resource handles for this update.
    const FTransform3f WorldTransform = Data.WorldTransform;
    const FVector3f LocalBoundsCenter(
        Data.BoundsCenter[0], Data.BoundsCenter[1], Data.BoundsCenter[2]);
    const float LocalBoundsRadius = Data.BoundsRadius;
    const bool bHasBounds = Data.bHasBounds;

    RenderFrameState->PendingSceneUpdates.Add(MakeRenderThreadCommand(
        [this, SceneId, ComponentId, WorldTransform, LocalBoundsCenter,
            LocalBoundsRadius, bHasBounds]()
        {
            if (RendererScenes)
            {
                RendererScenes->UpdatePrimitiveTransform(
                    SceneId, ComponentId, WorldTransform,
                    LocalBoundsCenter, LocalBoundsRadius, bHasBounds);
            }
        }));
}

void REngine::UnregisterWorldPrimitive(uint64_t SceneId, uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("REngine::UnregisterWorldPrimitive");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    RenderFrameState->PendingSceneUpdates.Add(MakeRenderThreadCommand(
        [this, SceneId, ComponentId]()
        {
            if (RendererScenes)
                RendererScenes->UnregisterPrimitive(SceneId, ComponentId);
        }));
}
