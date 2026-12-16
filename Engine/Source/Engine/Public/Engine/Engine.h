#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "Archive.h"
#include "Delegates/Delegate.h"
#include "Engine/FrameTime.h"
#include "RHI/Types.h"
#include "Subsystems/Subsystem.h"
#include "Containers/Array.h"
#include "Engine.generated.h"


struct FApplicationEvent;
class RWorld;

enum class EWorldContextType : uint8_t
{
    Game,
    Editor,
    PlayInEditor,
    Preview
};

struct FWorldContext
{
    RWorld* World = nullptr;
    RGameInstance* GameInstance = nullptr;
    EWorldContextType Type = EWorldContextType::Game;
};

RCLASS()
class REngine: public RObject
{
    GENERATED()
public:
    //RObject Interface begin.
    Engine_API virtual void Serialize(FArchive& Ar) override;
    //RObject Interface end.
    
    Engine_API virtual void Init();
    Engine_API virtual void Start();
    Engine_API virtual void Shutdown();
    Engine_API virtual void Tick(const FFrameTime& FrameTime);

    // Selected by the concrete engine configuration and consumed by RHI during startup.
    virtual ERHIGraphicsAPI GetGraphicsAPI() const { return ERHIGraphicsAPI::Default; }

    RWorld* GetWorld() const;\n    RGameInstance* GetGameInstance() const { return GameInstance; }\n\n    Engine_API RWorld* CreateWorld(EWorldContextType Type, RGameInstance* InGameInstance = nullptr);\n    Engine_API bool DestroyWorld(RWorld* InWorld);\n    Engine_API bool SetActiveWorld(RWorld* InWorld);\n    const TArray<FWorldContext>& GetWorldContexts() const { return WorldContexts; }\n\n    template <typename TSubsystem>\n    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }

    // Receives platform-agnostic input/window events after the platform queue is pumped.
    // Override in a project engine to route them to input, UI, and gameplay systems.
    Engine_API virtual void OnApplicationEvent(const FApplicationEvent& Event);

public:
    DECLARE_EVENT(REngine, FOnExitRequested);
    FOnExitRequested OnExitRequested;
    void RequestExit() { OnExitRequested.Broadcast(); }

private:
    RGameInstance* GameInstance = nullptr; // Session lifetime is independent of world lifetime.\n    TArray<FWorldContext> WorldContexts;\n    int32_t ActiveWorldContextIndex = -1;\n    FSubsystemCollection<REngineSubsystem> Subsystems;
};
extern Engine_API class REngine* GEngine;
