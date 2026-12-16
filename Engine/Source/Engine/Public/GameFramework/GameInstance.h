#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "Containers/Array.h"
#include "Subsystems/Subsystem.h"
#include "GameInstance.generated.h"

class RPlayer;

RCLASS()
class Engine_API RGameInstance : public RObject
{
    GENERATED()
public:
    RGameInstance();
    ~RGameInstance() override;

    Engine_API void InitializeSubsystems();
    Engine_API void DeinitializeSubsystems();
    Engine_API void TickSubsystems(float DeltaSeconds);
    Engine_API RPlayer* CreatePlayer();
    Engine_API bool DestroyPlayer(RPlayer* Player);
    const TArray<RPlayer*>& GetPlayers() const { return Players; }

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }

private:
    FSubsystemCollection<RGameInstanceSubsystem> Subsystems;
    TArray<RPlayer*> Players;
};
