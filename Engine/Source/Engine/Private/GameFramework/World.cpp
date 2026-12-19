#include "GameFramework/World.h"

#include "Async/ThreadContext.h"
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/PrimitiveComponent.h>

#include "GameFramework/GameRule.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/Player.h"

#include "Application/ApplicationEvent.h"
#include "GameFramework/Camera.h"
#include "GameFramework/PlayerController.h"
#include "Engine/Engine.h"

RWorld::RWorld()
    : Subsystems(this)
{
}

RWorld::~RWorld() = default;

void RWorld::BeginDestroy()
{
    FThreadContext::CheckGameThread("RWorld::BeginDestroy");

    ClearGameRule();
    DeinitializeSubsystems();

    // RObject destroys children in its base destructor, which runs only after
    // RWorld members have been destroyed. Destroy them here while the World's lifetime
    // and Engine association are still intact, so components can unregister safely.
    DestroyChildren();
    WorldObjectIds.Empty();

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
        GameRule->BeginPlay();

    if (GameInstance)
        for (RPlayer* Player : GameInstance->GetPlayers())
            GameRule->AddPlayer(Player);
    return true;
}

void RWorld::ClearGameRule()
{
    if (!GameRule)
        return;

    while (!GameRule->GetPlayers().IsEmpty())
        GameRule->RemovePlayer(GameRule->GetPlayers()[GameRule->GetPlayers().Num() - 1]);

    if (bHasBegunPlay)
        GameRule->EndPlay();

    Destroy(GameRule);
    GameRule = nullptr;
}

void RWorld::BeginPlay()
{
    if (bHasBegunPlay)
        return;

    if (!Subsystems.IsInitialized())
        InitializeSubsystems();

    bHasBegunPlay = true;
    TArray<uint64_t> BegunObjects;
    for (;;)
    {
        uint64_t NextObjectId = 0;
        for (int32_t Index = 0; Index < WorldObjectIds.Num(); ++Index)
        {
            const uint64_t ObjectId = WorldObjectIds[Index];
            if (!BegunObjects.Contains(ObjectId))
            {
                NextObjectId = ObjectId;
                break;
            }
        }

        if (NextObjectId == 0)
            break;

        BegunObjects.Add(NextObjectId);
        if (WObject* WorldObject =
                Cast<WObject>(FObjectRegistry::Get().FindInstance(NextObjectId)))
        {
            WorldObject->BeginPlay();
        }
    }
}

void RWorld::Tick(float DeltaSeconds)
{
    Subsystems.Tick(DeltaSeconds);

    if (!bHasBegunPlay)
        return;

    const TArray<uint64_t> ObjectIDs = WorldObjectIds;
    for (uint64_t ObjectID : ObjectIDs)
    {
        if (WObject* WorldObject =
                Cast<WObject>(FObjectRegistry::Get().FindInstance(ObjectID)))
            WorldObject->Tick(DeltaSeconds);
    }

    // Primitive registration and render-state changes are propagated by component
    // lifecycle callbacks and setters. No discovery pass is required during Tick.
}

void RWorld::DispatchInputEvent(const FApplicationEvent& Event)
{
    const TArray<uint64_t> ObjectIDs = WorldObjectIds;
    for (uint64_t ObjectID : ObjectIDs)
        if (WPlayerController* Controller =
                Cast<WPlayerController>(FObjectRegistry::Get().FindInstance(ObjectID)))
            Controller->ProcessInputEvent(Event);
}

WCamera* RWorld::GetActiveCamera() const
{
    for (uint64_t ObjectID : WorldObjectIds)
        if (WCamera* Camera = Cast<WCamera>(FObjectRegistry::Get().FindInstance(ObjectID)))
            if (Camera->IsActive())
                return Camera;
    return nullptr;
}

WCameraComponent* RWorld::GetActiveCameraComponent() const
{
    TArray<uint64_t> PendingObjects = WorldObjectIds;

    while (!PendingObjects.IsEmpty())
    {
        const uint64_t ObjectID = PendingObjects[PendingObjects.Num() - 1];
        PendingObjects.RemoveAt(PendingObjects.Num() - 1);
        WObject* Owner = Cast<WObject>(FObjectRegistry::Get().FindInstance(ObjectID));
        if (!Owner)
            continue;

        for (RObject* Child : Owner->GetChildren())
        {
            if (WCameraComponent* Camera = Cast<WCameraComponent>(Child))
                if (Camera->IsActive())
                    return Camera;
            if (Cast<WObject>(Child))
                PendingObjects.Add(Child->GetUniqueID());
        }
    }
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
    const uint64_t ObjectId = WorldObject.GetUniqueID();
    if (ObjectId != 0 && !WorldObjectIds.Contains(ObjectId))
        WorldObjectIds.Add(ObjectId);
}

void RWorld::UnregisterWorldObject(uint64_t ObjectId)
{
    FThreadContext::CheckGameThread("RWorld::UnregisterWorldObject");
    for (int32_t Index = WorldObjectIds.Num() - 1; Index >= 0; --Index)
    {
        if (WorldObjectIds[Index] == ObjectId)
        {
            WorldObjectIds.RemoveAt(Index);
            return;
        }
    }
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

void RWorld::UnregisterPrimitiveComponent(uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("RWorld::UnregisterPrimitiveComponent");
    if (REngine* Engine = GetTypedOuter<REngine>())
        Engine->UnregisterWorldPrimitive(GetUniqueID(), ComponentId);
}
