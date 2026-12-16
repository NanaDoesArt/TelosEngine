#include "Subsystems/Subsystem.h"

#include "Engine/Engine.h"
#include "GameFramework/World.h"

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

    Player->DeinitializeSubsystems();
    Destroy(Player);
    Players.RemoveAt(Index);
    return true;
}
