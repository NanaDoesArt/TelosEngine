#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "GameFramework/WorldObject.h"
#include "Subsystems/Subsystem.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

#include "World.generated.h"

class WCamera;
class WPrimitiveComponent;
class WCameraComponent;
class WLightComponent;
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

    void Serialize(FArchive& Ar) override;
    bool RebuildRuntimeStateAfterLoad();

    void InitializeSubsystems();
    void DeinitializeSubsystems();
    bool SetGameRuleClass(const FClassInfo* GameRuleClass);
    void ClearGameRule();
    WGameRule* GetGameRule() const { return GameRule; }
    void BeginPlay();
    void Tick(float DeltaSeconds);
    void DispatchInputEvent(const FApplicationEvent& Event);

    bool HasBegunPlay() const { return bHasBegunPlay; }
    bool IsRuntimeContextReady() const { return bRuntimeContextReady; }
    bool IsShuttingDown() const { return bIsShuttingDown; }
    RGameInstance* GetGameInstance() const { return GameInstance; }

    // World objects are persistent WObjects whose Outer chain reaches this World without
    // passing through another WObject. Plain RObject intermediaries may exist in the chain;
    // nested WObjects/components remain owned by their nearest WObject and are not listed.
    // Enumeration order is not stable when objects are removed; use IDs for identity.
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
    friend class WCameraComponent;
    friend class WLightComponent;
    void SetGameInstance(RGameInstance* InGameInstance) { GameInstance = InGameInstance; }
    void SetRuntimeContextReady(bool bReady) { bRuntimeContextReady = bReady; }

    void RegisterWorldObject(WObject& WorldObject);
    void UnregisterWorldObject(uint64_t ObjectId);
    void QueueBeginPlayObject(WObject& WorldObject);
    void DispatchPendingBeginPlayObjects();
    void RegisterCameraComponent(WCameraComponent& Component);
    void UnregisterCameraComponent(uint64_t ComponentId);

    void RegisterPrimitiveComponent(WPrimitiveComponent& Component);
    void UpdatePrimitiveComponent(WPrimitiveComponent& Component);
    void UpdatePrimitiveComponentTransform(WPrimitiveComponent& Component);
    void UnregisterPrimitiveComponent(uint64_t ComponentId);

    void RegisterLightComponent(WLightComponent& Component);
    void UpdateLightComponent(WLightComponent& Component);
    void UnregisterLightComponent(uint64_t ComponentId);
    FSubsystemCollection<RWorldSubsystem> Subsystems;

    // Persistent authored membership; WorldObjectIds and its index are runtime caches.
    RPROPERTY()
    TArray<WObject*> WorldObjects;

    // Dense world-object storage with an ID-to-index map. Registration and swap-removal are
    // O(1); the array remains useful for cache-friendly ticking and indexed public queries.
    TArray<uint64_t> WorldObjectIds;
    TMap<uint64_t, int32_t> WorldObjectIndices;
    TArray<uint64_t> WorldTickObjectSnapshot;

    // BeginPlay is a work queue because callbacks may spawn additional world objects.
    // The set deduplicates queued root actors and skips any that have already started.
    TArray<uint64_t> PendingBeginPlayObjectIds;
    TSet<uint64_t> BegunPlayObjectIds;

    // Camera lookup must not traverse every world object and component every frame.
    TArray<uint64_t> CameraObjectIds;
    TArray<uint64_t> CameraComponentIds;

    // Serialized world policy instance; intentionally excluded from the placed-actor list.
    RPROPERTY()
    WGameRule* GameRule = nullptr;

    // Context ownership and lifecycle flags are reconstructed by REngine after load/clone.
    RPROPERTY(Transient, DuplicateTransient)
    RGameInstance* GameInstance = nullptr;
    RPROPERTY(Transient, DuplicateTransient)
    bool bHasBegunPlay = false;
    RPROPERTY(Transient, DuplicateTransient)
    bool bIsDispatchingPendingBeginPlay = false;
    RPROPERTY(Transient, DuplicateTransient)
    bool bRuntimeContextReady = false;
    RPROPERTY(Transient, DuplicateTransient)
    bool bIsShuttingDown = false;
};

extern Engine_API RWorld* GWorld;
