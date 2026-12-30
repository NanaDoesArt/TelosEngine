#include "GameFramework/Player.h"

#include "GameFramework/GameInstance.h"
#include "GameFramework/GameRule.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerUnit.h"
#include "GameFramework/World.h"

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

WPlayerController* RPlayer::InitializePlayerController(
    RWorld* World, const FClassInfo* ControllerClass)
{
    if (!World || World->GetGameInstance() != GetTypedOuter<RGameInstance>())
        return nullptr;

    if (PlayerController && PlayerController->GetWorld() == World)
        return PlayerController;

    return SpawnPlayerController(World, ControllerClass);
}

WPlayerController* RPlayer::SpawnPlayerController(
    RWorld* World, const FClassInfo* ControllerClass)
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
