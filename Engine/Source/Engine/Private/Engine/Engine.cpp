#include "Engine/Engine.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/World.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"
#include "Core.h"

#include "Modules/ModuleManager.h"
#include "RenderCore/ShaderProgramFactory.h"

Engine_API RWorld* GWorld = nullptr;

namespace
{
    TUniquePtr<FRenderDevice> GEngineRenderDevice;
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

    FRenderDeviceDesc DeviceDesc;
    DeviceDesc.GraphicsAPI = GetGraphicsAPI();
#if !defined(NDEBUG)
    DeviceDesc.bEnableDebug = true;
#endif
    DeviceDesc.bVSync = true;

    GEngineRenderDevice = MakeUnique<FRenderDevice>();
    if (!GEngineRenderDevice->Initialize(DeviceDesc))
    {
        TELOS_LOG(LogCore, Error, "[Engine] RenderCore could not initialize a rendering device.");
    }

    const TArray<IShaderProgramFactory*> ShaderProviders =
        FModuleManager::Get().GetModularFeatures<IShaderProgramFactory>();
    IShaderProgramFactory* ShaderPrograms = ShaderProviders.IsEmpty()
        ? nullptr
        : ShaderProviders[0];
    if (!ShaderPrograms)
        TELOS_LOG(LogCore, Error, "[Engine] No shader-program provider is registered.");

    FSurfaceApplication::Get().Initialize(GEngineRenderDevice.Get(), ShaderPrograms);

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

    FSurfaceApplication::Destroy();

    if (GEngineRenderDevice.IsValid())
    {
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

    TArray<RWorld*> Worlds;
    for (const FWorldContext& Context : WorldContexts)
        if (Context.World)
            Worlds.Add(Context.World);
    for (RWorld* World : Worlds)
        World->Tick(DeltaSeconds);

    // Each Surface window owns its frame boundary and presents after all of its
    // ordered layers (including scene viewports) have rendered.
    if (GEngineRenderDevice.IsValid() && GEngineRenderDevice->IsInitialized())
        Application.Render(DeltaSeconds);

    if (Application.IsExitRequested())
        RequestExit();
}

void REngine::OnApplicationEvent(const FApplicationEvent& Event)
{
    if (RWorld* World = GetWorld())
        World->DispatchInputEvent(Event);
}
