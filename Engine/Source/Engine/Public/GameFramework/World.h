#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "GameFramework/WorldObject.h"
#include "Subsystems/Subsystem.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

#include "World.generated.h"

class WCamera;
class WPrimitiveComponent;
class WCameraComponent;
class WGameRule;
class FApplicationEvent;
class FScene;
class FSceneViewport;
class RDefaultEngine;
class RGameInstance;

RCLASS(config=Engine)
class Engine_API RWorld final : public RObject
{
    GENERATED()

public:
    RWorld();
    ~RWorld() override;

    void InitializeSubsystems();
    void DeinitializeSubsystems();
    bool SetGameRuleClass(const FClassInfo* GameRuleClass);
    void ClearGameRule();
    WGameRule* GetGameRule() const { return GameRule; }
    void BeginPlay();
    void Tick(float DeltaSeconds);
    void DispatchInputEvent(const FApplicationEvent& Event);

    bool HasBegunPlay() const { return bHasBegunPlay; }
    RGameInstance* GetGameInstance() const { return GameInstance; }

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }
    WCamera* GetActiveCamera() const;
    WCameraComponent* GetActiveCameraComponent() const;

protected:
    void BeginDestroy() override;

private:
    friend class FSceneViewport;
    friend class RDefaultEngine;
    friend class REngine;
    friend class WPrimitiveComponent;
    void SetGameInstance(RGameInstance* InGameInstance) { GameInstance = InGameInstance; }
    FScene& GetScene() const;
    void RegisterPrimitiveComponent(WPrimitiveComponent& Component);
    void UpdatePrimitiveComponent(WPrimitiveComponent& Component);
    void UnregisterPrimitiveComponent(uint64_t ComponentId);
    void ClearScenePrimitives();

    TUniquePtr<FScene> Scene;
    TArray<uint64_t> RegisteredPrimitiveComponentIds;
    TArray<uint64_t> RegisteredPrimitiveIds;
    FSubsystemCollection<RWorldSubsystem> Subsystems;
    WGameRule* GameRule = nullptr;
    RGameInstance* GameInstance = nullptr;
    bool bHasBegunPlay = false;
};

extern Engine_API RWorld* GWorld;
