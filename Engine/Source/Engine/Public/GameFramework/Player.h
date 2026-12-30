#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "Subsystems/Subsystem.h"
#include "Player.generated.h"

class RWorld;
class RGameInstance;
class WGameRule;
class WPlayerController;
class WPlayerUnit;

RCLASS()
class Engine_API RPlayer : public RObject
{
    GENERATED()
public:
    RPlayer();
    ~RPlayer() override;

    void InitializeSubsystems();
    void DeinitializeSubsystems();
    void TickSubsystems(float DeltaSeconds);
    bool Possess(WPlayerUnit* Unit);
    WPlayerController* GetPlayerController() const { return PlayerController; }

    // Ensure this player has a controller in the supplied World, including
    // standalone worlds that do not use a WGameRule.
    WPlayerController* InitializePlayerController(
        RWorld* World, const FClassInfo* ControllerClass = nullptr);

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }

private:
    friend class WPlayerController;
    friend class RGameInstance;
    friend class WGameRule;

    WPlayerController* SpawnPlayerController(
        RWorld* World, const FClassInfo* ControllerClass = nullptr);
    void DestroyPlayerController();

    void SetPlayerController(WPlayerController* Controller) { PlayerController = Controller; }
    void SetGameRule(WGameRule* InGameRule) { GameRule = InGameRule; }

    WGameRule* GameRule = nullptr;
    FSubsystemCollection<RPlayerSubsystem> Subsystems;
    WPlayerController* PlayerController = nullptr;
};
