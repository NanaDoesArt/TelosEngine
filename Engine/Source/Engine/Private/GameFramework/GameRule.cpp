#include "GameFramework/GameRule.h"

#include "GameFramework/GameInstance.h"
#include "GameFramework/Player.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/World.h"

bool WGameRule::AddPlayer(RPlayer* Player)
{
    RWorld* World = GetWorld();
    RGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    if (!Player || !World || World->IsShuttingDown() || !GameInstance ||
        Player->GetTypedOuter<RGameInstance>() != GameInstance ||
        Players.Contains(Player))
        return false;

    if (WPlayerController* ExistingController = Player->GetPlayerController())
        if (ExistingController->GetWorld() != World)
            Player->DestroyPlayerController();

    if (Player->GameRule)
        Player->GameRule->RemovePlayer(Player);

    Players.Add(Player);
    Player->SetGameRule(this);
    OnPlayerJoined(Player);
    return true;
}

bool WGameRule::RemovePlayer(RPlayer* Player)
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

    Player->SetGameRule(nullptr);
    OnPlayerLeaving(Player);
    Players.RemoveAt(Index);
    return true;
}

void WGameRule::EndPlay(RWorld* EndingWorld)
{
    while (!Players.IsEmpty())
        RemovePlayer(Players[Players.Num() - 1]);
    WObject::EndPlay(EndingWorld);
}

const FClassInfo* WGameRule::GetPlayerControllerClass(RPlayer* Player) const
{
    return nullptr;
}

void WGameRule::OnPlayerJoined(RPlayer* Player)
{
    if (Player)
        Player->SpawnPlayerController(GetWorld(), GetPlayerControllerClass(Player));
}

void WGameRule::OnPlayerLeaving(RPlayer* Player)
{
    if (!Player)
        return;

    WPlayerController* Controller = Player->GetPlayerController();
    if (Controller && Controller->GetWorld() == GetWorld())
        Player->DestroyPlayerController();
}
