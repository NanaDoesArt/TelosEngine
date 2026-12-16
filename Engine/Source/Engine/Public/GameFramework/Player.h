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

    Engine_API void InitializeSubsystems();
    Engine_API void DeinitializeSubsystems();
    Engine_API void TickSubsystems(float DeltaSeconds);
    Engine_API bool Possess(WPlayerUnit* Unit);
    WPlayerController* GetPlayerController() const { return PlayerController; }

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }

private:
    friend class WPlayerController;
    friend class RGameInstance;
    friend class WGameRule;

    Engine_API WPlayerController* SpawnPlayerController(
        RWorld* World, const FClassInfo* ControllerClass = nullptr);
    Engine_API void DestroyPlayerController();

    void SetPlayerController(WPlayerController* Controller) { PlayerController = Controller; }
    void SetGameRule(WGameRule* InGameRule) { GameRule = InGameRule; }

    WGameRule* GameRule = nullptr;
    FSubsystemCollection<RPlayerSubsystem> Subsystems;
    WPlayerController* PlayerController = nullptr;
};
