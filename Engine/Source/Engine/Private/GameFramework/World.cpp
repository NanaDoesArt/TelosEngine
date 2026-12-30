#include "GameFramework/World.h"

#include "Async/ThreadContext.h"
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/PrimitiveComponent.h>
#include <GameFramework/Components/LightComponent.h>

#include "GameFramework/GameRule.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/Player.h"

#include "Application/ApplicationEvent.h"
#include "GameFramework/Camera.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Components/Component.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Serialization.h"
#include "Engine/Engine.h"

#include <chrono>

namespace
{
    void RemoveWorldObjectId(TArray<uint64_t>& ObjectIds, uint64_t ObjectId)
    {
        for (int32_t Index = ObjectIds.Num() - 1; Index >= 0; --Index)
        {
            if (ObjectIds[Index] == ObjectId)
            {
                // Camera selection historically followed registration order. Camera
                // lists are small, so preserve that order rather than swap-removing.
                ObjectIds.RemoveAt(Index);
                return;
            }
        }
    }
}

RWorld::RWorld()
    : Subsystems(this)
{
}

RWorld::~RWorld() = default;

void RWorld::Serialize(FArchive& Ar)
{
    RObject::Serialize(Ar);
}

bool RWorld::RebuildRuntimeStateAfterLoad()
{
    FThreadContext::CheckGameThread("RWorld::RebuildRuntimeStateAfterLoad");

    TArray<WComponent*> Components;
    TArray<WSceneComponent*> SceneComponents;
    TArray<RObject*> SeenOwnedObjects;
    TArray<RObject*> PendingOwnedObjects;

    // These are the authored roots of the runtime hierarchy. GameRule is deliberately
    // not in WorldObjects, but its owned object/component tree is just as real as an
    // actor's tree and must be reconstructed after both load and duplication.
    for (WObject* WorldObject : WorldObjects)
    {
        if (!WorldObject || WorldObject->GetWorld() != this ||
            WorldObject->GetTypedOuter<WObject>() != nullptr ||
            !WorldObject->IsWorldPersistent())
            return false;
        PendingOwnedObjects.Add(WorldObject);
    }

    if (GameRule)
    {
        if (GameRule->GetOuter() != this || GameRule->GetWorld() != this ||
            GameRule->IsWorldPersistent())
            return false;
        PendingOwnedObjects.Add(GameRule);
    }

    // Walk the complete Outer tree. Plain RObject intermediaries do not own runtime
    // components themselves, but a nested WObject beneath one still belongs to this
    // world and must have its component state reconstructed.
    for (int32_t ObjectIndex = 0; ObjectIndex < PendingOwnedObjects.Num(); ++ObjectIndex)
    {
        RObject* OwnedObject = PendingOwnedObjects[ObjectIndex];
        if (!OwnedObject || SeenOwnedObjects.Contains(OwnedObject))
            return false;
        SeenOwnedObjects.Add(OwnedObject);

        WObject* Owner = Cast<WObject>(OwnedObject);
        if (Owner)
        {
            if (Owner->GetWorld() != this)
                return false;

            for (WComponent* Component : Owner->GetComponents())
            {
                if (!Component || Components.Contains(Component) ||
                    Component->GetOwner() != Owner || Component->GetWorld() != this)
                    return false;

                Components.Add(Component);
                if (WSceneComponent* SceneComponent = Cast<WSceneComponent>(Component))
                    SceneComponents.Add(SceneComponent);
            }

            // Every non-component WObject owns a root scene component. Components
            // intentionally have no actor root of their own.
            if (!Cast<WComponent>(Owner))
            {
                WSceneComponent* RootComponent = Owner->GetRootComponent();
                if (!RootComponent || RootComponent->GetOwner() != Owner ||
                    !Components.Contains(RootComponent))
                    return false;
            }
        }

        for (RObject* Child : OwnedObject->GetChildren())
        {
            if (!Child || Child->GetOuter() != OwnedObject)
                return false;

            if (WObject* ChildObject = Cast<WObject>(Child))
            {
                if (ChildObject->GetWorld() != this)
                    return false;

                if (WComponent* ChildComponent = Cast<WComponent>(ChildObject))
                {
                    WObject* ComponentOwner = ChildComponent->GetOwner();
                    if (!ComponentOwner || ComponentOwner->GetWorld() != this ||
                        !ComponentOwner->GetComponents().Contains(ChildComponent))
                        return false;
                }
            }

            PendingOwnedObjects.Add(Child);
        }
    }

    // Rebuild attachment traversal caches from serialized parent references.
    for (WSceneComponent* Component : SceneComponents)
        Component->AttachedChildIds.Empty();

    for (WSceneComponent* Component : SceneComponents)
    {
        WSceneComponent* Parent = Component->GetAttachParent();
        if (!Parent)
            continue;
        if (Parent->GetWorld() != this || !SceneComponents.Contains(Parent))
            return false;

        int32_t Depth = 0;
        for (WSceneComponent* Ancestor = Parent; Ancestor;
             Ancestor = Ancestor->GetAttachParent())
        {
            if (Ancestor == Component || ++Depth > SceneComponents.Num())
                return false;
        }

        if (!Parent->AttachedChildIds.Contains(Component->GetUniqueID()))
            Parent->AttachedChildIds.Add(Component->GetUniqueID());
    }

    // Compute transforms before callbacks republish their state to the renderer.
    for (WSceneComponent* Component : SceneComponents)
        if (!Component->GetAttachParent())
            Component->UpdateComponentToWorld();

    for (WComponent* Component : Components)
        Component->RefreshRegistration(true);

    // Player links are session state, not saved authored state. Rebuild them against
    // the target GameInstance only after the GameRule's component tree is ready.
    if (GameRule && GameInstance)
        for (RPlayer* Player : GameInstance->GetPlayers())
            if (Player && !GameRule->AddPlayer(Player))
                return false;

    return true;
}

void RWorld::BeginDestroy()
{
    FThreadContext::CheckGameThread("RWorld::BeginDestroy");
    if (bIsShuttingDown)
        return;
    bIsShuttingDown = true;

    // Let the gameplay rule perform its final player/controller cleanup while
    // World objects and subsystems are still alive.
    ClearGameRule();

    // End gameplay while World subsystems and renderer registrations are still valid.
    // Snapshot identities because EndPlay callbacks may destroy or reparent World roots.
    TArray<uint64_t> WorldObjectSnapshot;
    WorldObjectSnapshot.Reserve(WorldObjectIds.Num());
    for (uint64_t ObjectId : WorldObjectIds)
        WorldObjectSnapshot.Add(ObjectId);
    for (uint64_t ObjectId : WorldObjectSnapshot)
        if (WObject* WorldObject =
                Cast<WObject>(FObjectRegistry::Get().FindInstance(ObjectId));
            WorldObject && WorldObject->GetWorld() == this &&
            WorldObject->HasBegunPlayInCurrentWorld())
            WorldObject->EndPlayHierarchy(this);

    // Destroy owned WorldObjects/components while World subsystems are still alive.
    // Their BeginDestroy/OnUnregister callbacks remove renderer and gameplay registrations.
    // RObject destroys children in its base destructor, which runs only after RWorld
    // members have been destroyed, so this must happen here.
    DestroyChildren();

    DeinitializeSubsystems();

    WorldObjects.Empty();
    WorldObjectIds.Empty();
    WorldObjectIndices.Empty();
    WorldTickObjectSnapshot.Empty();
    PendingBeginPlayObjectIds.Empty();
    BegunPlayObjectIds.Empty();
    CameraObjectIds.Empty();
    CameraComponentIds.Empty();

    RObject::BeginDestroy();
}

void RWorld::InitializeSubsystems()
{
    Subsystems.Initialize();
}

void RWorld::DeinitializeSubsystems()
{
    ClearGameRule();
    Subsystems.Deinitialize();
}

bool RWorld::SetGameRuleClass(const FClassInfo* GameRuleClass)
{
    if (bIsShuttingDown)
        return false;
    if (!GameRuleClass)
    {
        ClearGameRule();
        return true;
    }

    const FClassInfo* BaseClass =
        FObjectRegistry::Get().FindClass(WGameRule::StaticClassName());
    if (!BaseClass || GameRuleClass == BaseClass ||
        !GameRuleClass->IsChildOf(BaseClass))
        return false;

    WGameRule* NewGameRule = NewObject<WGameRule>(this, GameRuleClass);
    if (!NewGameRule)
        return false;

    ClearGameRule();
    GameRule = NewGameRule;
    if (bHasBegunPlay)
    {
        GameRule->BeginPlay();
        // A rule created from inside another object's BeginPlay may already be in the
        // world's pending queue. Mark the explicit start so that queue entry is skipped.
        BegunPlayObjectIds.Add(GameRule->GetUniqueID());
    }

    if (GameInstance)
        for (RPlayer* Player : GameInstance->GetPlayers())
            GameRule->AddPlayer(Player);

    // Drain actors spawned by the replacement rule only after its PostConstruct and
    // BeginPlay callbacks have returned.
    DispatchPendingBeginPlayObjects();
    return true;
}

void RWorld::ClearGameRule()
{
    if (!GameRule)
        return;

    // Let the rule inspect its player list during EndPlay. The fallback cleanup
    // handles rules that never entered play or overrides that omit the base callback.
    if (GameRule->HasBegunPlayInCurrentWorld())
        GameRule->EndPlayHierarchy(this);

    while (!GameRule->GetPlayers().IsEmpty())
        GameRule->RemovePlayer(GameRule->GetPlayers()[GameRule->GetPlayers().Num() - 1]);

    // During World destruction the registry has already frozen the entire Outer tree.
    // Leave the GameRule in that tree; the World's child-destruction pass will release it
    // after all root EndPlay callbacks have completed.
    if (!bIsShuttingDown)
        Destroy(GameRule);
    GameRule = nullptr;
}

void RWorld::BeginPlay()
{
    if (bIsShuttingDown || bHasBegunPlay)
        return;

    if (!Subsystems.IsInitialized())
        InitializeSubsystems();

    using FClock = std::chrono::steady_clock;
    const FClock::time_point BeginPlayStart = FClock::now();

    bHasBegunPlay = true;
    PendingBeginPlayObjectIds.Empty(WorldObjectIds.Num());
    BegunPlayObjectIds.Empty();
    BegunPlayObjectIds.Reserve(WorldObjectIds.Num());

    // The game rule is a runtime policy object, not a persistent WorldObject.
    // Start it before draining the world-object queue so spawned actors are included.
    if (GameRule && BegunPlayObjectIds.Add(GameRule->GetUniqueID()))
        GameRule->BeginPlay();

    for (uint64_t ObjectId : WorldObjectIds)
        PendingBeginPlayObjectIds.Add(ObjectId);

    DispatchPendingBeginPlayObjects();

    const int32_t BegunObjectCount = BegunPlayObjectIds.Num();
    const double BeginPlayMs = std::chrono::duration<double, std::milli>(
        FClock::now() - BeginPlayStart).count();
    TELOS_LOG(LogCore, Info,
        "[World] BeginPlay completed for {} world object(s) in {:.3f} ms.",
        BegunObjectCount, BeginPlayMs);
}

void RWorld::Tick(float DeltaSeconds)
{
    if (bIsShuttingDown)
        return;

    Subsystems.Tick(DeltaSeconds);

    if (!bHasBegunPlay)
        return;

    // Newly registered roots are initialized at this safe lifecycle boundary,
    // after their complete construction/PostConstruct chain has returned.
    DispatchPendingBeginPlayObjects();

    // Keep a stable iteration snapshot while callbacks are allowed to add/remove
    // objects. Reuse its capacity instead of allocating a fresh array every frame.
    WorldTickObjectSnapshot.Empty(WorldObjectIds.Num());
    for (uint64_t ObjectId : WorldObjectIds)
        WorldTickObjectSnapshot.Add(ObjectId);

    for (uint64_t ObjectId : WorldTickObjectSnapshot)
    {
        if (WorldObjectIndices.Contains(ObjectId))
        {
            if (WObject* WorldObject =
                    Cast<WObject>(FObjectRegistry::Get().FindInstance(ObjectId));
                WorldObject && WorldObject->GetWorld() == this)
                WorldObject->Tick(DeltaSeconds);
        }
    }

    // Player controllers are transient session objects, not persistent WorldObjects.
    // Tick the controllers owned by this World's GameInstance separately.
    if (GameInstance)
    {
        TArray<uint64_t> PlayerControllerIds;
        const TArray<RPlayer*>& Players = GameInstance->GetPlayers();
        PlayerControllerIds.Reserve(Players.Num());
        for (RPlayer* Player : Players)
            if (WPlayerController* Controller = Player ? Player->GetPlayerController() : nullptr;
                Controller && Controller->GetWorld() == this)
                PlayerControllerIds.Add(Controller->GetUniqueID());

        for (uint64_t ControllerId : PlayerControllerIds)
        {
            WPlayerController* Controller =
                Cast<WPlayerController>(FObjectRegistry::Get().FindInstance(ControllerId));
            RPlayer* Player = Controller ? Controller->GetPlayer() : nullptr;
            if (Controller && Controller->GetWorld() == this && Player
                && Player->GetTypedOuter<RGameInstance>() == GameInstance
                && Player->GetPlayerController() == Controller)
                Controller->Tick(DeltaSeconds);
        }
    }

    // Primitive registration and render-state changes are propagated by component
    // lifecycle callbacks and setters. No discovery pass is required during Tick.
}

void RWorld::DispatchInputEvent(const FApplicationEvent& Event)
{
    if (bIsShuttingDown || !GameInstance)
        return;

    const TArray<RPlayer*>& Players = GameInstance->GetPlayers();
    TArray<uint64_t> PlayerControllerIds;
    PlayerControllerIds.Reserve(Players.Num());
    for (RPlayer* Player : Players)
        if (WPlayerController* Controller = Player ? Player->GetPlayerController() : nullptr;
            Controller && Controller->GetWorld() == this)
            PlayerControllerIds.Add(Controller->GetUniqueID());

    if (Event.Type == EApplicationEventType::MouseButtonDown)
        TELOS_LOG(LogCore, Info,
            "[WorldInputTrace] World {} dispatch click window={} players={} controllers={}",
            GetUniqueID(), Event.WindowId, Players.Num(), PlayerControllerIds.Num());

    for (uint64_t ControllerId : PlayerControllerIds)
    {
        WPlayerController* Controller =
            Cast<WPlayerController>(FObjectRegistry::Get().FindInstance(ControllerId));
        RPlayer* Player = Controller ? Controller->GetPlayer() : nullptr;
        if (!Controller || Controller->GetWorld() != this || !Player
            || Player->GetTypedOuter<RGameInstance>() != GameInstance
            || Player->GetPlayerController() != Controller)
            continue;

        if (Event.Type == EApplicationEventType::MouseButtonDown)
            TELOS_LOG(LogCore, Info,
                "[WorldInputTrace] Dispatching click to player controller {}",
                Controller->GetUniqueID());
        Controller->ProcessInputEvent(Event);
    }
}

WCamera* RWorld::GetActiveCamera() const
{
    for (uint64_t ObjectId : CameraObjectIds)
        if (WCamera* Camera = Cast<WCamera>(FObjectRegistry::Get().FindInstance(ObjectId)))
            if (Camera->IsActive())
                return Camera;
    return nullptr;
}

WCameraComponent* RWorld::GetActiveCameraComponent() const
{
    for (uint64_t ComponentId : CameraComponentIds)
        if (WCameraComponent* Camera = Cast<WCameraComponent>(
                FObjectRegistry::Get().FindInstance(ComponentId)))
            if (Camera->IsActive())
                return Camera;
    return nullptr;
}

WObject* RWorld::GetWorldObject(int32_t Index) const
{
    if (Index < 0 || Index >= WorldObjectIds.Num())
        return nullptr;
    return Cast<WObject>(FObjectRegistry::Get().FindInstance(WorldObjectIds[Index]));
}

void RWorld::RegisterWorldObject(WObject& WorldObject)
{
    FThreadContext::CheckGameThread("RWorld::RegisterWorldObject");
    if (bIsShuttingDown || !WorldObject.IsWorldPersistent() ||
        WorldObject.GetWorld() != this ||
        WorldObject.GetTypedOuter<WObject>() != nullptr)
        return;

    const uint64_t ObjectId = WorldObject.GetUniqueID();
    if (ObjectId == 0 || WorldObjectIndices.Contains(ObjectId))
        return;

    const int32_t Index = WorldObjectIds.Num();
    WorldObjectIds.Add(ObjectId);
    WorldObjectIndices.Add(ObjectId, Index);
    if (!WorldObjects.Contains(&WorldObject))
        WorldObjects.Add(&WorldObject);

    if (Cast<WCamera>(&WorldObject))
        CameraObjectIds.Add(ObjectId);

    // Objects registered during startup or later runtime callbacks join the same
    // non-recursive work queue. BeginPlay is drained at a safe World lifecycle boundary,
    // never from inside PostConstruct.
    if (bHasBegunPlay)
        PendingBeginPlayObjectIds.Add(ObjectId);
}

void RWorld::QueueBeginPlayObject(WObject& WorldObject)
{
    FThreadContext::CheckGameThread("RWorld::QueueBeginPlayObject");
    if (bIsShuttingDown || !bHasBegunPlay || WorldObject.GetWorld() != this)
        return;

    WObject* Owner = WorldObject.GetTypedOuter<WObject>();
    if (!Owner || !Owner->HasBegunPlayInCurrentWorld())
        return;

    const uint64_t ObjectId = WorldObject.GetUniqueID();
    if (ObjectId != 0 && !BegunPlayObjectIds.Contains(ObjectId) &&
        !PendingBeginPlayObjectIds.Contains(ObjectId))
        PendingBeginPlayObjectIds.Add(ObjectId);
}

void RWorld::DispatchPendingBeginPlayObjects()
{
    if (bIsShuttingDown || !bHasBegunPlay || bIsDispatchingPendingBeginPlay)
        return;

    bIsDispatchingPendingBeginPlay = true;
    struct FScopedDispatchFlag
    {
        bool& Value;
        ~FScopedDispatchFlag() { Value = false; }
    } ResetDispatchFlag{bIsDispatchingPendingBeginPlay};

    for (int32_t NextIndex = 0; NextIndex < PendingBeginPlayObjectIds.Num(); ++NextIndex)
    {
        const uint64_t ObjectId = PendingBeginPlayObjectIds[NextIndex];
        WObject* WorldObject =
            Cast<WObject>(FObjectRegistry::Get().FindInstance(ObjectId));
        if (!WorldObject || WorldObject->GetWorld() != this)
            continue;

        // Root objects are queued by RegisterWorldObject; nested objects are queued
        // from PostConstruct when their nearest WObject owner is already playing.
        if (!WorldObjectIndices.Contains(ObjectId))
        {
            WObject* Owner = WorldObject->GetTypedOuter<WObject>();
            if (!Owner || !Owner->HasBegunPlayInCurrentWorld())
                continue;
        }

        if (!BegunPlayObjectIds.Add(ObjectId))
            continue;

        WorldObject->BeginPlay();
    }

    PendingBeginPlayObjectIds.Empty();
}

void RWorld::UnregisterWorldObject(uint64_t ObjectId)
{
    FThreadContext::CheckGameThread("RWorld::UnregisterWorldObject");

    const int32_t* FoundIndex = WorldObjectIndices.Find(ObjectId);
    if (!FoundIndex)
        return;

    const int32_t Index = *FoundIndex;
    const int32_t LastIndex = WorldObjectIds.Num() - 1;
    if (Index != LastIndex)
    {
        const uint64_t MovedObjectId = WorldObjectIds[LastIndex];
        WorldObjectIds[Index] = MovedObjectId;
        WorldObjectIndices.Add(MovedObjectId, Index);
    }
    WorldObjectIds.RemoveAtSwap(Index);
    WorldObjectIndices.Remove(ObjectId);
    for (int32_t PersistentIndex = WorldObjects.Num() - 1;
         PersistentIndex >= 0; --PersistentIndex)
    {
        if (WorldObjects[PersistentIndex] &&
            WorldObjects[PersistentIndex]->GetUniqueID() == ObjectId)
            WorldObjects.RemoveAtSwap(PersistentIndex);
    }
    BegunPlayObjectIds.Remove(ObjectId);
    RemoveWorldObjectId(CameraObjectIds, ObjectId);
}

void RWorld::RegisterCameraComponent(WCameraComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::RegisterCameraComponent");
    const uint64_t ComponentId = Component.GetUniqueID();
    if (ComponentId != 0 && !CameraComponentIds.Contains(ComponentId))
        CameraComponentIds.Add(ComponentId);
}

void RWorld::UnregisterCameraComponent(uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("RWorld::UnregisterCameraComponent");
    RemoveWorldObjectId(CameraComponentIds, ComponentId);
}

void RWorld::RegisterPrimitiveComponent(WPrimitiveComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::RegisterPrimitiveComponent");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->RegisterWorldPrimitive(GetUniqueID(), Component.GetUniqueID(), Component.GetRenderData());
}

void RWorld::UpdatePrimitiveComponent(WPrimitiveComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::UpdatePrimitiveComponent");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->UpdateWorldPrimitive(GetUniqueID(), Component.GetUniqueID(), Component.GetRenderData());
}

void RWorld::UpdatePrimitiveComponentTransform(WPrimitiveComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::UpdatePrimitiveComponentTransform");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->UpdateWorldPrimitiveTransform(
            GetUniqueID(), Component.GetUniqueID(), Component.GetRenderData());
}

void RWorld::UnregisterPrimitiveComponent(uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("RWorld::UnregisterPrimitiveComponent");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->UnregisterWorldPrimitive(GetUniqueID(), ComponentId);
}

void RWorld::RegisterLightComponent(WLightComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::RegisterLightComponent");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->RegisterWorldLight(
            GetUniqueID(), Component.GetUniqueID(), Component.GetRenderData());
}

void RWorld::UpdateLightComponent(WLightComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::UpdateLightComponent");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->UpdateWorldLight(
            GetUniqueID(), Component.GetUniqueID(), Component.GetRenderData());
}

void RWorld::UnregisterLightComponent(uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("RWorld::UnregisterLightComponent");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->UnregisterWorldLight(GetUniqueID(), ComponentId);
}
