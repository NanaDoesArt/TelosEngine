#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "GameFramework/WorldObject.h"
#include "Subsystems/Subsystem.h"
#include "Templates/SmartPointer.h"
#include "World.generated.h"

class WCamera;
class WCameraComponent;
class FApplicationEvent;
class FScene;
class FSceneViewport;
class RDefaultEngine;

RCLASS(config=Engine)
class Engine_API RWorld final : public RObject
{
    GENERATED()

public:
    RWorld();
    ~RWorld() override;

    void InitializeSubsystems();
    void DeinitializeSubsystems();
    void BeginPlay();
    void Tick(float DeltaSeconds);
    void DispatchInputEvent(const FApplicationEvent& Event);

    bool HasBegunPlay() const { return bHasBegunPlay; }

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }
    WCamera* GetActiveCamera() const;
    WCameraComponent* GetActiveCameraComponent() const;

private:
    friend class FSceneViewport;
    friend class RDefaultEngine;
    FScene& GetScene() const;

    TUniquePtr<FScene> Scene;
    FSubsystemCollection<RWorldSubsystem> Subsystems;
    bool bHasBegunPlay = false;
};

extern Engine_API RWorld* GWorld;
