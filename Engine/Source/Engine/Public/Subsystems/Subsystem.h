#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "Containers/Array.h"
#include "Logging/Log.h"
#include "Subsystem.generated.h"

class RWorld;
class RGameInstance;
class REngine;

RCLASS(Abstract)
class Engine_API RSubsystem : public RObject
{
    GENERATED()
public:
    virtual void Initialize() {}
    virtual void Deinitialize() {}
    virtual void Tick(float DeltaSeconds) {}
};

RCLASS(Abstract)
class Engine_API RWorldSubsystem : public RSubsystem
{
    GENERATED()
public:
    RWorld* GetWorld() const;
};

RCLASS(Abstract)
class Engine_API RGameInstanceSubsystem : public RSubsystem
{
    GENERATED()
public:
    RGameInstance* GetGameInstance() const;
};

RCLASS(Abstract)
class Engine_API REngineSubsystem : public RSubsystem
{
    GENERATED()
public:
    REngine* GetEngine() const;
};

RCLASS(Abstract)
class Engine_API REditorSubsystem : public RSubsystem
{
    GENERATED()
};

RCLASS()
class Engine_API RGameInstance : public RObject
{
    GENERATED()
public:
    Engine_API void InitializeSubsystems();
    Engine_API void DeinitializeSubsystems();
    Engine_API void TickSubsystems(float DeltaSeconds);

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const
    {
        static_assert(std::is_base_of_v<RGameInstanceSubsystem, TSubsystem>,
            "TSubsystem must derive from RGameInstanceSubsystem.");
        for (RObject* Child : GetChildren())
            if (TSubsystem* Subsystem = Cast<TSubsystem>(Child))
                return Subsystem;
        return nullptr;
    }

private:
    class FSubsystemCollection<RGameInstanceSubsystem>* Subsystems = nullptr;
};
