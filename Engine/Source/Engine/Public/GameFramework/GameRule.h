#pragma once

#include "EngineAPI.h"
#include "GameFramework/WorldObject.h"
#include "Containers/Array.h"
#include "GameRule.generated.h"

class RPlayer;

// A world-owned gameplay policy object. Projects derive from this type to define
// rules for an individual world (mode, scoring, spawning, win/loss conditions, etc.).
RCLASS(Abstract)
class Engine_API WGameRule : public WObject
{
    GENERATED()
public:
    bool IsWorldPersistent() const override { return false; }
    bool AddPlayer(RPlayer* Player);
    bool RemovePlayer(RPlayer* Player);
    const TArray<RPlayer*>& GetPlayers() const { return Players; }

    void EndPlay(RWorld* EndingWorld) override;

protected:
    // Return nullptr to use the base WPlayerController class.
    virtual const FClassInfo* GetPlayerControllerClass(RPlayer* Player) const;
    virtual void OnPlayerJoined(RPlayer* Player);
    virtual void OnPlayerLeaving(RPlayer* Player);

private:
    // The target GameInstance re-associates players after a world is loaded or duplicated.
    RPROPERTY(Transient, DuplicateTransient)
    TArray<RPlayer*> Players;
};
