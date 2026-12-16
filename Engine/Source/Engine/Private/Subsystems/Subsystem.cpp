#include "Subsystems/Subsystem.h"

#include "Engine/Engine.h"
#include "GameFramework/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerUnit.h"
#include "GameFramework/GameRule.h"

RWorld* RWorldSubsystem::GetWorld() const
{
    return GetTypedOuter<RWorld>();
}

RGameInstance* RGameInstanceSubsystem::GetGameInstance() const
{
    return GetTypedOuter<RGameInstance>();
}

RPlayer* RPlayerSubsystem::GetPlayer() const
{
    return GetTypedOuter<RPlayer>();
}

REngine* REngineSubsystem::GetEngine() const
{
    return GetTypedOuter<REngine>();
}

RPlayer::RPlayer()
    : Subsystems(this)
{
}

RPlayer::~RPlayer()
{
    if (GameRule)
        GameRule->RemovePlayer(this);
    DestroyPlayerController();
    DeinitializeSubsystems();
}

void RPlayer::InitializeSubsystems()
{
    Subsystems.Initialize();
}

void RPlayer::DeinitializeSubsystems()
{
    Subsystems.Deinitialize();
}

void RPlayer::TickSubsystems(float DeltaSeconds)
{
    Subsystems.Tick(DeltaSeconds);
}

WPlayerController* RPlayer::SpawnPlayerController(RWorld* World, const FClassInfo* ControllerClass)
{
    if (!World || !World->GetGameInstance() ||
        World->GetGameInstance() != GetTypedOuter<RGameInstance>())
        return nullptr;

    const FClassInfo* BaseClass =
        FObjectRegistry::Get().FindClass(WPlayerController::StaticClassName());
    if (!BaseClass)
        return nullptr;

    if (!ControllerClass)
        ControllerClass = BaseClass;

    if (!ControllerClass->IsChildOf(BaseClass))
        return nullptr;

    WPlayerController* NewController =
        NewObject<WPlayerController>(World, ControllerClass);
    if (!NewController)
        return nullptr;

    DestroyPlayerController();
    PlayerController = NewController;
    NewController->SetPlayer(this);
    if (World->HasBegunPlay())
        NewController->BeginPlay();
    return NewController;
}

void RPlayer::DestroyPlayerController()
{
    if (!PlayerController)
        return;

    WPlayerController* Controller = PlayerController;
    PlayerController = nullptr;
    Controller->SetPlayer(nullptr);
    Controller->UnPossess();
    Destroy(Controller);
}

bool RPlayer::Possess(WPlayerUnit* Unit)
{
    if (!PlayerController || !Unit ||
        PlayerController->GetWorld() != Unit->GetWorld())
        return false;

    PlayerController->Possess(Unit);
    return PlayerController->GetControlledUnit() == Unit;
}

RGameInstance::RGameInstance()
    : Subsystems(this)
{
}

RGameInstance::~RGameInstance()
{
    DeinitializeSubsystems();
}

void RGameInstance::InitializeSubsystems()
{
    Subsystems.Initialize();
}

void RGameInstance::DeinitializeSubsystems()
{
    for (int32_t Index = Players.Num() - 1; Index >= 0; --Index)
    {
        RPlayer* Player = Players[Index];
        if (Player)
        {
            Player->DestroyPlayerController();
            Player->DeinitializeSubsystems();
            Destroy(Player);
        }
    }
    Players.Empty();
    Subsystems.Deinitialize();
}

void RGameInstance::TickSubsystems(float DeltaSeconds)
{
    Subsystems.Tick(DeltaSeconds);
    for (RPlayer* Player : Players)
        if (Player)
            Player->TickSubsystems(DeltaSeconds);
}

RPlayer* RGameInstance::CreatePlayer()
{
    RPlayer* Player = NewObject<RPlayer>(this);
    if (!Player)
        return nullptr;

    Players.Add(Player);
    Player->InitializeSubsystems();
    return Player;
}

bool RGameInstance::DestroyPlayer(RPlayer* Player)
{
    if (!Player)
        return false;

    int32_t Index = -1;
    for (int32_t Candidate = 0; Candidate < Players.Num(); ++Candidate)
        if (Players[Candidate] == Player)
        {
            Index = Candidate;
            break;
        }
    if (Index < 0)
        return false;

    Player->DestroyPlayerController();
    Player->DeinitializeSubsystems();
    Destroy(Player);
    Players.RemoveAt(Index);
    return true;
}
