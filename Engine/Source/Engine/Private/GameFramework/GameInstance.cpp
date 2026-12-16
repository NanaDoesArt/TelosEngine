#include "GameFramework/GameInstance.h"

#include "Engine/Engine.h"
#include "GameFramework/GameRule.h"
#include "GameFramework/Player.h"
#include "GameFramework/World.h"

namespace
{
    RWorld* FindPlayerWorld(REngine* Engine, RGameInstance* GameInstance)
    {
        if (!Engine || !GameInstance)
            return nullptr;

        RWorld* ActiveWorld = Engine->GetWorld();
        for (const FWorldContext& Context : Engine->GetWorldContexts())
            if (Context.World == ActiveWorld &&
                Context.GameInstance == GameInstance &&
                (Context.Type == EWorldContextType::Game ||
                 Context.Type == EWorldContextType::PlayInEditor))
                return Context.World;

        const EWorldContextType PreferredTypes[] = {
            EWorldContextType::Game,
            EWorldContextType::PlayInEditor
        };
        for (EWorldContextType PreferredType : PreferredTypes)
            for (const FWorldContext& Context : Engine->GetWorldContexts())
                if (Context.GameInstance == GameInstance &&
                    Context.Type == PreferredType)
                    return Context.World;

        return nullptr;
    }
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
        if (!Player)
            continue;

        if (Player->GameRule)
            Player->GameRule->RemovePlayer(Player);
        Player->DestroyPlayerController();
        Player->DeinitializeSubsystems();
        Destroy(Player);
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

    if (REngine* Engine = GetTypedOuter<REngine>())
        if (RWorld* World = FindPlayerWorld(Engine, this))
            if (WGameRule* GameRule = World->GetGameRule())
                GameRule->AddPlayer(Player);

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

    if (Player->GameRule)
        Player->GameRule->RemovePlayer(Player);
    Player->DestroyPlayerController();
    Player->DeinitializeSubsystems();
    Players.RemoveAt(Index);
    Destroy(Player);
    return true;
}
