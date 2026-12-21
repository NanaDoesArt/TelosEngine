#include "Engine/Engine.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/World.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"
#include "Core.h"

#include "Modules/ModuleManager.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Async/ThreadContext.h"
#include "GameFramework/Components/PrimitiveComponent.h"
#include "Engine/SceneViewportManager.h"
#include "Renderer/Scene.h"
#include "Renderer/RendererSceneManager.h"

#include <chrono>
#include <algorithm>
#include <utility>

Engine_API RWorld* GWorld = nullptr;

namespace
{
    FScenePrimitive MakeScenePrimitive(const FPrimitiveComponentRenderData& Data)
    {
        FScenePrimitive Primitive;
        Primitive.VertexBuffer = Data.VertexBuffer;
        Primitive.IndexBuffer = Data.IndexBuffer;
        Primitive.Program = Data.Program;
        Primitive.ShaderSource = Data.ShaderSource;
        Primitive.ViewProjectionUniform = Data.ViewProjectionUniform;
        Primitive.WorldTransformUniform = Data.WorldTransformUniform;
        if (Data.BaseColorSampler.IsValid() && Data.BaseColorTexture.IsValid())
        {
            FDrawTextureBinding Binding;
            Binding.Stage = 0;
            Binding.SamplerUniform = Data.BaseColorSampler;
            Binding.Texture = Data.BaseColorTexture;
            Primitive.TextureBindings.Add(Binding);
        }
        Primitive.PipelineState = Data.PipelineState;
        Primitive.Transform = Data.WorldTransform;
        Primitive.VertexCount = Data.VertexCount;
        Primitive.IndexCount = Data.IndexCount;
        Primitive.FirstVertex = Data.FirstVertex;
        Primitive.FirstIndex = Data.FirstIndex;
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
}

REngine::REngine()
    : Subsystems(this)
{
}

REngine::~REngine() = default;

RWorld* REngine::GetWorld() const
{
    return ActiveWorldContextIndex >= 0 &&
        ActiveWorldContextIndex < WorldContexts.Num()
        ? WorldContexts[ActiveWorldContextIndex].World
        : nullptr;
}

RWorld* REngine::CreateWorld(EWorldContextType Type, RGameInstance* InGameInstance)
{
    RWorld* NewWorld = NewObject<RWorld>(this);
    if (!NewWorld)
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create a world.");
        return nullptr;
    }

    if (RendererScenes.IsValid() && !CreateRendererScene(NewWorld->GetUniqueID()))
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create a Renderer scene for the new World.");
        Destroy(NewWorld);
        return nullptr;
    }

    NewWorld->SetGameInstance(InGameInstance);
    NewWorld->InitializeSubsystems();
    FWorldContext Context;
    Context.World = NewWorld;
    Context.GameInstance = InGameInstance;
    Context.Type = Type;
    WorldContexts.Add(Context);

    if (ActiveWorldContextIndex < 0)
        SetActiveWorld(NewWorld);

    OnWorldLoaded.Broadcast(NewWorld, Type);
    return NewWorld;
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

    FSurfaceApplication::Get().Initialize(RenderDevice.Get());
    SceneViewportManager = MakeShared<FSceneViewportManager>();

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
    return Command && RenderThread.IsValid() && RenderThread->IsRunning()
        && RenderThread->ExecuteSync(std::move(Command));
}

void REngine::Start()
{
    for (const FWorldContext& Context : WorldContexts)
        if (Context.World &&
            (Context.Type == EWorldContextType::Game ||
             Context.Type == EWorldContextType::PlayInEditor))
            Context.World->BeginPlay();
}

void REngine::Shutdown()
{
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
}

void REngine::Tick(const FFrameTime& FrameTime)
{
    using FClock = std::chrono::steady_clock;
    const bool bCollectRenderStats = GetEnableRenderStats();
    const FClock::time_point FrameStart = bCollectRenderStats ? FClock::now() : FClock::time_point{};
    const auto ElapsedMs = [](FClock::time_point Start, FClock::time_point End) -> double
    {
        return std::chrono::duration<double, std::milli>(End - Start).count();
    };

    FSurfaceApplication& Application = FSurfaceApplication::Get();
    FClock::time_point StageStart = bCollectRenderStats ? FClock::now() : FClock::time_point{};
    Application.Tick();

    TArray<FApplicationEvent> Events;
    Application.DrainEvents(Events);
    for (const FApplicationEvent& Event : Events)
        OnApplicationEvent(Event);
    const double ApplicationPumpMs = bCollectRenderStats
        ? ElapsedMs(StageStart, FClock::now()) : 0.0;

    StageStart = bCollectRenderStats ? FClock::now() : FClock::time_point{};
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
    const double GameplayTickMs = bCollectRenderStats
        ? ElapsedMs(StageStart, FClock::now()) : 0.0;

    double PrepareRenderMs = 0.0;
    double RenderSyncMs = 0.0;
    double RenderThreadWorkMs = 0.0;
    double SceneViewportRenderMs = 0.0;
    double SurfaceRenderMs = 0.0;
    double RetireResourcesMs = 0.0;

    // Engine coordinates scene rendering before Surface opens its window frames.
    // Scene outputs are therefore ready for Surface to composite and present.
    if (RenderDevice.IsValid() && RenderDevice->IsInitialized()
        && RenderThread.IsValid() && RenderThread->IsRunning())
    {
        // PrepareRender is the only rendering stage allowed to inspect World/gameplay
        // state. The Render Thread only consumes the resulting view snapshots.
        StageStart = bCollectRenderStats ? FClock::now() : FClock::time_point{};
        PrepareRender(DeltaSeconds);
        PrepareRenderMs = bCollectRenderStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        FRenderThread::FCommand RenderCommand = CreateRenderCommand(DeltaSeconds);
        StageStart = bCollectRenderStats ? FClock::now() : FClock::time_point{};
        if (!RenderThread->ExecuteSync(
            [this, RenderCommand = std::move(RenderCommand), &Application, DeltaSeconds,
                bCollectRenderStats, &RenderThreadWorkMs, &SceneViewportRenderMs,
                &SurfaceRenderMs, &RetireResourcesMs]() mutable
        {
            using FRenderClock = std::chrono::steady_clock;
            const FRenderClock::time_point RenderThreadStart =
                bCollectRenderStats ? FRenderClock::now() : FRenderClock::time_point{};

            if (RenderCommand)
                RenderCommand();
            if (bCollectRenderStats)
                SceneViewportRenderMs = std::chrono::duration<double, std::milli>(
                    FRenderClock::now() - RenderThreadStart).count();

            FRenderClock::time_point SurfaceStart =
                bCollectRenderStats ? FRenderClock::now() : FRenderClock::time_point{};
            Application.Render(DeltaSeconds);
            if (bCollectRenderStats)
                SurfaceRenderMs = std::chrono::duration<double, std::milli>(
                    FRenderClock::now() - SurfaceStart).count();

            FRenderClock::time_point RetireStart =
                bCollectRenderStats ? FRenderClock::now() : FRenderClock::time_point{};
            if (RendererScenes.IsValid())
                RendererScenes->CollectRetiredResources();
            if (bCollectRenderStats)
            {
                const FRenderClock::time_point RenderThreadEnd = FRenderClock::now();
                RetireResourcesMs = std::chrono::duration<double, std::milli>(
                    RenderThreadEnd - RetireStart).count();
                RenderThreadWorkMs = std::chrono::duration<double, std::milli>(
                    RenderThreadEnd - RenderThreadStart).count();
            }
        }))
        {
            TELOS_LOG(LogCore, Error,
                "[Engine] Failed to dispatch the frame to the Render Thread.");
        }
        RenderSyncMs = bCollectRenderStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;
    }

    if (Application.IsExitRequested())
        RequestExit();

    if (bCollectRenderStats)
    {
        const double RenderQueueWaitMs =
            std::max(0.0, RenderSyncMs - RenderThreadWorkMs);
        const double TotalFrameMs = ElapsedMs(FrameStart, FClock::now());
        const double Samples[9] = {
            ApplicationPumpMs, GameplayTickMs, PrepareRenderMs,
            RenderQueueWaitMs, RenderThreadWorkMs, SceneViewportRenderMs,
            SurfaceRenderMs, RetireResourcesMs, TotalFrameMs
        };

        for (uint32_t Index = 0; Index < 9; ++Index)
        {
            RenderStatsAccumulatedMs[Index] += Samples[Index];
            RenderStatsMaximumMs[Index] = std::max(RenderStatsMaximumMs[Index], Samples[Index]);
        }

        if (++RenderStatsFrameCount >= 120)
        {
            const double Scale = 1.0 / static_cast<double>(RenderStatsFrameCount);
            TELOS_LOG(LogCore, Info,
                "[EngineStats] frames={} avg_fps={} avg_ms: app_pump={} gameplay={} prepare_render={} "
                "render_queue_wait={} render_thread_work={} scene_viewports={} surface_render={} "
                "retire_resources={} total_frame={} max_total_frame_ms={}.",
                RenderStatsFrameCount,
                1000.0 / (RenderStatsAccumulatedMs[8] * Scale),
                RenderStatsAccumulatedMs[0] * Scale,
                RenderStatsAccumulatedMs[1] * Scale,
                RenderStatsAccumulatedMs[2] * Scale,
                RenderStatsAccumulatedMs[3] * Scale,
                RenderStatsAccumulatedMs[4] * Scale,
                RenderStatsAccumulatedMs[5] * Scale,
                RenderStatsAccumulatedMs[6] * Scale,
                RenderStatsAccumulatedMs[7] * Scale,
                RenderStatsAccumulatedMs[8] * Scale,
                RenderStatsMaximumMs[8]);
            RenderStatsFrameCount = 0;
            for (uint32_t Index = 0; Index < 9; ++Index)
            {
                RenderStatsAccumulatedMs[Index] = 0.0;
                RenderStatsMaximumMs[Index] = 0.0;
            }
        }
    }
}

void REngine::OnApplicationEvent(const FApplicationEvent& Event)
{
    if (RWorld* World = GetWorld())
        World->DispatchInputEvent(Event);
}

void REngine::PrepareRender(float DeltaSeconds)
{
    if (SceneViewportManager)
        SceneViewportManager->PrepareRender(DeltaSeconds);
}

FRenderThread::FCommand REngine::CreateRenderCommand(float)
{
    // Capture renderer-owned state on the Game Thread. The Render Thread command
    // must not call back into REngine or dereference a gameplay object.
    return [ViewportManager = SceneViewportManager,
            RendererScenesPtr = RendererScenes.Get(),
            ShaderPrograms = ShaderProgramFactory,
            bEnableRenderStats = GetEnableRenderStats()]()
    {
        if (ViewportManager && RendererScenesPtr)
            ViewportManager->RenderPrepared(
                *RendererScenesPtr, ShaderPrograms, bEnableRenderStats);
    };
}


bool REngine::CreateRendererScene(uint64_t SceneId)
{
    FThreadContext::CheckGameThread("REngine::CreateRendererScene");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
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
    bool bRegistered = false;
    if (!RenderThread->ExecuteSync([this, SceneId, ComponentId, Primitive, &bRegistered]()
    {
        bRegistered = RendererScenes->RegisterPrimitive(SceneId, ComponentId, Primitive);
    }) || !bRegistered)
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Failed to register component {} in Renderer scene {}.",
            ComponentId, SceneId);
    }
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
    RenderThread->ExecuteSync([this, SceneId, ComponentId, Primitive]()
    {
        RendererScenes->UpdatePrimitive(SceneId, ComponentId, Primitive);
    });
}

void REngine::UnregisterWorldPrimitive(uint64_t SceneId, uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("REngine::UnregisterWorldPrimitive");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    RenderThread->ExecuteSync([this, SceneId, ComponentId]()
    {
        RendererScenes->UnregisterPrimitive(SceneId, ComponentId);
    });
}
