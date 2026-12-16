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

REngine* REngineSubsystem::GetEngine() const
{
    return GetTypedOuter<REngine>();
}

RGameInstance::RGameInstance()
    : Subsystems(this)
{
}

void RGameInstance::InitializeSubsystems()
{
    Subsystems.Initialize();
}

void RGameInstance::DeinitializeSubsystems()
{
    Subsystems.Deinitialize();
}

void RGameInstance::TickSubsystems(float DeltaSeconds)
{
    Subsystems.Tick(DeltaSeconds);
}
