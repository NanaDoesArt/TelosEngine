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

    // World objects (actors) are the direct WObject children of the World. Components
    // live under their owning world object and are not part of this list.
    const TArray<uint64_t>& GetWorldObjectIds() const { return WorldObjectIds; }
    int32_t GetWorldObjectCount() const { return WorldObjectIds.Num(); }
    WObject* GetWorldObject(int32_t Index) const;

    template <typename TObject>
    TObject* SpawnObject()
    {
        static_assert(std::is_base_of_v<WObject, TObject>,
            "SpawnObject requires a WObject-derived type.");
        return NewObject<TObject>(this);
    }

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
    friend class WObject;
    friend class WPrimitiveComponent;
    void SetGameInstance(RGameInstance* InGameInstance) { GameInstance = InGameInstance; }

    void RegisterWorldObject(WObject& WorldObject);
    void UnregisterWorldObject(uint64_t ObjectId);

    void RegisterPrimitiveComponent(WPrimitiveComponent& Component);
    void UpdatePrimitiveComponent(WPrimitiveComponent& Component);
    void UnregisterPrimitiveComponent(uint64_t ComponentId);
    FSubsystemCollection<RWorldSubsystem> Subsystems;
    TArray<uint64_t> WorldObjectIds;
    WGameRule* GameRule = nullptr;
    RGameInstance* GameInstance = nullptr;
    bool bHasBegunPlay = false;
};

extern Engine_API RWorld* GWorld;
