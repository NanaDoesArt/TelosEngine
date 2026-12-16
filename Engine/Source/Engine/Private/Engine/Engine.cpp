#include "Engine/Engine.h"
#include "GameFramework/World.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"
#include "Core.h"
#include "RHI/RHIDevice.h"
#include "Modules/ModuleManager.h"
#include "RenderCore/ShaderProgramFactory.h"

Engine_API RWorld* GWorld = nullptr;

namespace
{
    TUniquePtr<IRHIDevice> GEngineRenderDevice;
}

REngine::REngine()
    : Subsystems(this)
{
}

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

    NewWorld->InitializeSubsystems();
    FWorldContext Context;
    Context.World = NewWorld;
    Context.GameInstance = InGameInstance;
    Context.Type = Type;
    WorldContexts.Add(Context);

    if (ActiveWorldContextIndex < 0)
        SetActiveWorld(NewWorld);

    // Notify only after the context and its world subsystems are ready.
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

    // Move away from the world before destroying it so listeners never receive a
    // dangling previous-world pointer from OnActiveWorldChanged.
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

    // The world and its subsystems are still alive during this notification.
    OnWorldUnloaded.Broadcast(InWorld, ContextType);
    InWorld->DeinitializeSubsystems();
    Destroy(InWorld);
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
    FSurfaceApplication::Create();

    GEngineRenderDevice = CreateRHIDevice();
    if (GEngineRenderDevice.IsValid())
    {
        FRHIDeviceDesc DeviceDesc;
        DeviceDesc.GraphicsAPI = GetGraphicsAPI();
#if !defined(NDEBUG)
        DeviceDesc.bEnableDebug = true;
#endif
        DeviceDesc.bVSync = true;

        if (!GEngineRenderDevice->Initialize(DeviceDesc))
        {
            TELOS_LOG(LogCore, Error, "[Engine] Failed to initialize the RHI device.");
            GEngineRenderDevice.Reset();
        }
    }
    else
    {
        TELOS_LOG(LogCore, Error, "[Engine] No RHI backend is available.");
    }

    const TArray<IShaderProgramFactory*> ShaderProviders =
        FModuleManager::Get().GetModularFeatures<IShaderProgramFactory>();
    IShaderProgramFactory* ShaderPrograms = ShaderProviders.IsEmpty()
        ? nullptr
        : ShaderProviders[0];
    if (!ShaderPrograms)
        TELOS_LOG(LogCore, Error, "[Engine] No shader-program provider is registered.");

    FSurfaceApplication::Get().Initialize(GEngineRenderDevice.Get(), ShaderPrograms);

    // Engine services are available before engine subsystems initialize.
    Subsystems.Initialize();

    GameInstance = NewObject<RGameInstance>(this);
    if (!GameInstance)
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the game instance.");
        return;
    }
    GameInstance->InitializeSubsystems();

    // A game world is associated with the session, but is owned by the engine's
    // world-context collection. Editor and preview worlds need no game instance.
    CreateWorld(EWorldContextType::Game, GameInstance);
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
    // Subsystems are deinitialized while their engine services and owner objects are alive.
    for (int32_t Index = WorldContexts.Num() - 1; Index >= 0; --Index)
        if (WorldContexts[Index].World)
            WorldContexts[Index].World->DeinitializeSubsystems();

    if (GameInstance)
        GameInstance->DeinitializeSubsystems();
    Subsystems.Deinitialize();

    while (!WorldContexts.IsEmpty())
        DestroyWorld(WorldContexts[WorldContexts.Num() - 1].World);

    if (GameInstance)
    {
        Destroy(GameInstance);
        GameInstance = nullptr;
    }

    GWorld = nullptr;
    ActiveWorldContextIndex = -1;

    FSurfaceApplication::Destroy();

    if (GEngineRenderDevice.IsValid())
    {
        GEngineRenderDevice->WaitIdle();
        GEngineRenderDevice->Shutdown();
        GEngineRenderDevice.Reset();
    }
}

void REngine::Tick(const FFrameTime& FrameTime)
{
    FSurfaceApplication& Application = FSurfaceApplication::Get();
    Application.Tick();

    TArray<FApplicationEvent> Events;
    Application.DrainEvents(Events);
    for (const FApplicationEvent& Event : Events)
        OnApplicationEvent(Event);

    const float DeltaSeconds = static_cast<float>(FrameTime.DeltaSeconds);
    Subsystems.Tick(DeltaSeconds);
    if (GameInstance)
        GameInstance->TickSubsystems(DeltaSeconds);

    // Every registered world context may have an independent lifecycle (editor,
    // preview, PIE). A world that has not begun play does not tick gameplay objects.
    TArray<RWorld*> Worlds;
    for (const FWorldContext& Context : WorldContexts)
        if (Context.World)
            Worlds.Add(Context.World);
    for (RWorld* World : Worlds)
        World->Tick(DeltaSeconds);

    if (GEngineRenderDevice.IsValid() && GEngineRenderDevice->IsInitialized())
    {
        GEngineRenderDevice->BeginFrame();
        Application.Render(DeltaSeconds);
        GEngineRenderDevice->EndFrame();
    }

    if (Application.IsExitRequested())
        RequestExit();
}

void REngine::OnApplicationEvent(const FApplicationEvent& Event)
{
    if (RWorld* World = GetWorld())
        World->DispatchInputEvent(Event);
}
