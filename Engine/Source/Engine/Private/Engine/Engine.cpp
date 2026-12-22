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
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

Engine_API RWorld* GWorld = nullptr;

struct FEngineFrameMetrics
{
    bool bCollectStats = false;
    std::chrono::steady_clock::time_point EnqueuedAt{};
    double ApplicationPumpMs = 0.0;
    double GameplayTickMs = 0.0;
    double PrepareRenderMs = 0.0;
    double GameFrameSubmitMs = 0.0;
    double RenderQueueWaitMs = 0.0;
    double RenderThreadWorkMs = 0.0;
    double SceneViewportRenderMs = 0.0;
    double SurfaceRenderMs = 0.0;
    double RetireResourcesMs = 0.0;
    double RenderFrameLatencyMs = 0.0;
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
    double StatsAccumulatedMs[11] = {};
    double StatsMaximumMs[10] = {};
    std::chrono::steady_clock::time_point LastCompletionTime{};
};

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
    RenderFrameState = MakeUnique<FRenderFrameState>();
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
    const FClock::time_point FrameStart =
        bCollectRenderStats ? FClock::now() : FClock::time_point{};
    const auto ElapsedMs = [](FClock::time_point Start, FClock::time_point End) -> double
    {
        return std::chrono::duration<double, std::milli>(End - Start).count();
    };

    const bool bCanRender = RenderDevice.IsValid() && RenderDevice->IsInitialized()
        && RenderThread.IsValid() && RenderThread->IsRunning();

    // Bound CPU-side frames in flight. This permits Game Thread work to overlap
    // rendering, while preventing an unbounded queue if rendering falls behind.
    if (bCanRender && !WaitForRenderFrameSlot())
        return;

    FSurfaceApplication& Application = FSurfaceApplication::Get();
    FClock::time_point StageStart =
        bCollectRenderStats ? FClock::now() : FClock::time_point{};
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

    if (bCanRender)
    {
        // The Game Thread captures camera state and queues renderer scene mutations.
        // The Render Thread sees neither World objects nor mutable viewport staging.
        StageStart = bCollectRenderStats ? FClock::now() : FClock::time_point{};
        // Scene u_time follows the frame's real elapsed time, matching the
        // offscreen stress loop, instead of the clamped simulation delta.
        PrepareRender(static_cast<float>(FrameTime.RealDeltaSeconds));
        const double PrepareRenderMs = bCollectRenderStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        if (!FlushPendingSceneUpdates())
        {
            TELOS_LOG(LogCore, Error,
                "[Engine] Failed to queue pending scene updates; frame rendering was skipped.");
        }
        else
        {
            FRenderThread::FCommand RenderCommand = CreateRenderCommand(DeltaSeconds);
            FEngineFrameMetrics Metrics;
            Metrics.bCollectStats = bCollectRenderStats;
            Metrics.ApplicationPumpMs = ApplicationPumpMs;
            Metrics.GameplayTickMs = GameplayTickMs;
            Metrics.PrepareRenderMs = PrepareRenderMs;
            Metrics.GameFrameSubmitMs = bCollectRenderStats
                ? ElapsedMs(FrameStart, FClock::now()) : 0.0;
            Metrics.EnqueuedAt = bCollectRenderStats ? FClock::now() : FClock::time_point{};

            {
                std::lock_guard<std::mutex> Lock(RenderFrameState->Mutex);
                ++RenderFrameState->FramesInFlight;
            }

            FSurfaceApplication* ApplicationPtr = &Application;
            if (!RenderThread->Enqueue(
                [this, RenderCommand = std::move(RenderCommand), ApplicationPtr,
                    DeltaSeconds, Metrics]() mutable
            {
                using FRenderClock = std::chrono::steady_clock;
                const FRenderClock::time_point RenderThreadStart =
                    Metrics.bCollectStats ? FRenderClock::now() : FRenderClock::time_point{};

                if (Metrics.bCollectStats)
                {
                    Metrics.RenderQueueWaitMs = std::chrono::duration<double, std::milli>(
                        RenderThreadStart - Metrics.EnqueuedAt).count();
                }

                try
                {
                    ApplicationPtr->RenderFrame(
                        DeltaSeconds,
                        [&RenderCommand, &Metrics]()
                        {
                            const FRenderClock::time_point SceneStart =
                                Metrics.bCollectStats ? FRenderClock::now()
                                                      : FRenderClock::time_point{};
                            if (RenderCommand)
                                RenderCommand();
                            if (Metrics.bCollectStats)
                            {
                                Metrics.SceneViewportRenderMs =
                                    std::chrono::duration<double, std::milli>(
                                        FRenderClock::now() - SceneStart).count();
                            }
                        },
                        Metrics.bCollectStats ? &Metrics.SurfaceRenderMs : nullptr);

                    const FRenderClock::time_point RetireStart =
                        Metrics.bCollectStats ? FRenderClock::now() : FRenderClock::time_point{};
                    if (RendererScenes.IsValid())
                        RendererScenes->CollectRetiredResources();
                    if (Metrics.bCollectStats)
                    {
                        Metrics.RetireResourcesMs = std::chrono::duration<double, std::milli>(
                            FRenderClock::now() - RetireStart).count();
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
                    const FRenderClock::time_point RenderThreadEnd = FRenderClock::now();
                    Metrics.RenderThreadWorkMs = std::chrono::duration<double, std::milli>(
                        RenderThreadEnd - RenderThreadStart).count();
                    Metrics.RenderFrameLatencyMs = std::chrono::duration<double, std::milli>(
                        RenderThreadEnd - Metrics.EnqueuedAt).count();
                }

                // Release the command's immutable snapshot before signaling a free
                // frame slot; the viewport manager can now reuse that snapshot buffer.
                RenderCommand = FRenderThread::FCommand();

                // Always release the in-flight slot, even when scene rendering or
                // resource retirement raises an exception.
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
            if (Update)
                Update();
    }))
    {
        return true;
    }

    RenderFrameState->PendingSceneUpdates = eastl::move(*Updates);
    return false;
}

void REngine::CompleteRenderFrame(const FEngineFrameMetrics& Metrics)
{
    using FClock = std::chrono::steady_clock;
    if (!RenderFrameState.IsValid())
        return;

    double Averages[11] = {};
    double MaxRenderLatencyMs = 0.0;
    double RenderCompletionFPS = 0.0;
    uint32_t CompletedSampleCount = 0;

    {
        std::lock_guard<std::mutex> Lock(RenderFrameState->Mutex);

        if (Metrics.bCollectStats)
        {
            const FClock::time_point CompletionTime = FClock::now();
            double CompletionIntervalMs = 0.0;
            if (RenderFrameState->LastCompletionTime != FClock::time_point{})
            {
                CompletionIntervalMs = std::chrono::duration<double, std::milli>(
                    CompletionTime - RenderFrameState->LastCompletionTime).count();
                ++RenderFrameState->StatsCompletionIntervalCount;
            }
            RenderFrameState->LastCompletionTime = CompletionTime;

            const double Samples[11] = {
                Metrics.ApplicationPumpMs,
                Metrics.GameplayTickMs,
                Metrics.PrepareRenderMs,
                Metrics.RenderQueueWaitMs,
                Metrics.RenderThreadWorkMs,
                Metrics.SceneViewportRenderMs,
                Metrics.SurfaceRenderMs,
                Metrics.RetireResourcesMs,
                Metrics.GameFrameSubmitMs,
                Metrics.RenderFrameLatencyMs,
                CompletionIntervalMs
            };
            for (uint32_t Index = 0; Index < 11; ++Index)
            {
                RenderFrameState->StatsAccumulatedMs[Index] += Samples[Index];
                if (Index < 10)
                {
                    RenderFrameState->StatsMaximumMs[Index] =
                        std::max(RenderFrameState->StatsMaximumMs[Index], Samples[Index]);
                }
            }

            if (++RenderFrameState->StatsFrameCount >= 120)
            {
                CompletedSampleCount = RenderFrameState->StatsFrameCount;
                for (uint32_t Index = 0; Index < 11; ++Index)
                    Averages[Index] =
                        RenderFrameState->StatsAccumulatedMs[Index]
                        / static_cast<double>(CompletedSampleCount);
                MaxRenderLatencyMs = RenderFrameState->StatsMaximumMs[9];
                if (RenderFrameState->StatsCompletionIntervalCount > 0)
                {
                    const double AverageInterval =
                        RenderFrameState->StatsAccumulatedMs[10]
                        / static_cast<double>(RenderFrameState->StatsCompletionIntervalCount);
                    if (AverageInterval > 0.0)
                        RenderCompletionFPS = 1000.0 / AverageInterval;
                }

                RenderFrameState->StatsFrameCount = 0;
                RenderFrameState->StatsCompletionIntervalCount = 0;
                for (uint32_t Index = 0; Index < 11; ++Index)
                    RenderFrameState->StatsAccumulatedMs[Index] = 0.0;
                for (uint32_t Index = 0; Index < 10; ++Index)
                    RenderFrameState->StatsMaximumMs[Index] = 0.0;
            }
        }

        if (RenderFrameState->FramesInFlight > 0)
            --RenderFrameState->FramesInFlight;
    }

    RenderFrameState->FrameSlotAvailable.notify_one();

    if (CompletedSampleCount > 0)
    {
        TELOS_LOG(LogCore, Info,
            "[EngineStats] frames={} render_completion_fps={} avg_ms: app_pump={} gameplay={} "
            "prepare_render={} render_queue_wait={} render_thread_work={} scene_viewports={} "
            "surface_render={} retire_resources={} game_frame_submit={} render_frame_latency={} "
            "max_render_frame_latency={}.",
            CompletedSampleCount,
            RenderCompletionFPS,
            Averages[0], Averages[1], Averages[2], Averages[3], Averages[4],
            Averages[5], Averages[6], Averages[7], Averages[8], Averages[9],
            MaxRenderLatencyMs);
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
    // Move this frame's immutable view data into the command. The next Game Thread
    // PrepareRender may now build another snapshot without touching this one.
    TSharedPtr<FPreparedSceneFrame> PreparedFrame;
    if (SceneViewportManager)
        PreparedFrame = SceneViewportManager->TakePreparedFrame();

    return [ViewportManager = SceneViewportManager,
            RendererScenesPtr = RendererScenes.Get(),
            ShaderPrograms = ShaderProgramFactory,
            PreparedFrame = eastl::move(PreparedFrame),
            bEnableRenderStats = GetEnableRenderStats()]()
    {
        if (ViewportManager && RendererScenesPtr)
            ViewportManager->RenderPrepared(
                *RendererScenesPtr, ShaderPrograms, PreparedFrame, bEnableRenderStats);
    };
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
    RenderFrameState->PendingSceneUpdates.Add(
        [this, SceneId, ComponentId, Primitive]()
        {
            if (!RendererScenes
                || !RendererScenes->RegisterPrimitive(SceneId, ComponentId, Primitive))
            {
                TELOS_LOG(LogCore, Error,
                    "[Engine] Failed to register component {} in Renderer scene {}.",
                    ComponentId, SceneId);
            }
        });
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
    RenderFrameState->PendingSceneUpdates.Add(
        [this, SceneId, ComponentId, Primitive]()
        {
            if (RendererScenes)
                RendererScenes->UpdatePrimitive(SceneId, ComponentId, Primitive);
        });
}

void REngine::UnregisterWorldPrimitive(uint64_t SceneId, uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("REngine::UnregisterWorldPrimitive");
    if (!RenderThread.IsValid() || !RendererScenes.IsValid())
        return;

    RenderFrameState->PendingSceneUpdates.Add(
        [this, SceneId, ComponentId]()
        {
            if (RendererScenes)
                RendererScenes->UnregisterPrimitive(SceneId, ComponentId);
        });
}
