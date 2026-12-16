#include "Subsystems/Subsystem.h"

#include "Engine/Engine.h"
#include "GameFramework/World.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/Player.h"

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
