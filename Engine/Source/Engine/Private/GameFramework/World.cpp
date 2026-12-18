#include "GameFramework/World.h"

#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/PrimitiveComponent.h>

#include "GameFramework/GameRule.h"
#include "GameFramework/GameInstance.h"
#include "GameFramework/Player.h"

#include "Application/ApplicationEvent.h"
#include "GameFramework/Camera.h"
#include "GameFramework/PlayerController.h"
#include "Renderer/Scene.h"

RWorld::RWorld()
    : Scene(MakeUnique<FScene>()), Subsystems(this)
{
}

RWorld::~RWorld()
{
    ClearGameRule();
    DeinitializeSubsystems();
    ClearScenePrimitives();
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
        RObject* NextObject = nullptr;
        for (RObject* Child : GetChildren())
        {
            const uint64_t ObjectID = Child->GetUniqueID();
            if (!BegunObjects.Contains(ObjectID))
            {
                BegunObjects.Add(ObjectID);
                NextObject = FObjectRegistry::Get().FindInstance(ObjectID);
                if (NextObject)
                    break;
            }
        }

        if (!NextObject)
        {
            bool bHasPendingChild = false;
            for (RObject* Child : GetChildren())
                if (!BegunObjects.Contains(Child->GetUniqueID()))
                {
                    bHasPendingChild = true;
                    break;
                }
            if (!bHasPendingChild)
                break;
            continue;
        }

        if (WObject* WorldObject = Cast<WObject>(NextObject))
            WorldObject->BeginPlay();
    }
}

void RWorld::Tick(float DeltaSeconds)
{
    Subsystems.Tick(DeltaSeconds);

    if (!bHasBegunPlay)
        return;

    TArray<uint64_t> ObjectIDs;
    for (RObject* Child : GetChildren())
        ObjectIDs.Add(Child->GetUniqueID());

    for (uint64_t ObjectID : ObjectIDs)
    {
        RObject* Object = FObjectRegistry::Get().FindInstance(ObjectID);
        if (WObject* WorldObject = Cast<WObject>(Object))
            WorldObject->Tick(DeltaSeconds);
    }

    // Sync after gameplay ticks, before Engine schedules the scene renderer.
    SyncScenePrimitives();
}

void RWorld::DispatchInputEvent(const FApplicationEvent& Event)
{
    TArray<uint64_t> ObjectIDs;
    for (RObject* Child : GetChildren())
        ObjectIDs.Add(Child->GetUniqueID());

    for (uint64_t ObjectID : ObjectIDs)
        if (WPlayerController* Controller =
                Cast<WPlayerController>(FObjectRegistry::Get().FindInstance(ObjectID)))
            Controller->ProcessInputEvent(Event);
}

WCamera* RWorld::GetActiveCamera() const
{
    for (RObject* Object : GetChildren())
        if (WCamera* Camera = Cast<WCamera>(Object))
            if (Camera->IsActive())
                return Camera;
    return nullptr;
}

WCameraComponent* RWorld::GetActiveCameraComponent() const
{
    TArray<uint64_t> PendingObjects;
    for (RObject* Object : GetChildren())
        if (Cast<WObject>(Object))
            PendingObjects.Add(Object->GetUniqueID());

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

void RWorld::SyncScenePrimitives()
{
    if (!Scene.IsValid())
        return;

    TArray<uint64_t> CurrentComponentIds;
    TArray<WObject*> PendingObjects;
    for (RObject* Child : GetChildren())
        if (WObject* Object = Cast<WObject>(Child))
            PendingObjects.Add(Object);

    while (!PendingObjects.IsEmpty())
    {
        WObject* Object = PendingObjects[PendingObjects.Num() - 1];
        PendingObjects.RemoveAt(PendingObjects.Num() - 1);
        if (!Object)
            continue;

        if (WPrimitiveComponent* PrimitiveComponent = Cast<WPrimitiveComponent>(Object))
            CurrentComponentIds.Add(PrimitiveComponent->GetUniqueID());

        for (RObject* Child : Object->GetChildren())
            if (WObject* ChildObject = Cast<WObject>(Child))
                PendingObjects.Add(ChildObject);
    }

    for (WPrimitiveComponent* Component : CurrentComponents)
    {
        if (!Component)
            continue;

        const FPrimitiveComponentRenderData& Data = Component->GetRenderData();
        FScenePrimitive Primitive;
        Primitive.VertexBuffer = Data.VertexBuffer;
        Primitive.IndexBuffer = Data.IndexBuffer;
        Primitive.Program = Data.Program;
        Primitive.ShaderSource = Data.ShaderSource;
        Primitive.ViewProjectionUniform = Data.ViewProjectionUniform;
        Primitive.WorldTransformUniform = Data.WorldTransformUniform;
        Primitive.BaseColorSampler = Data.BaseColorSampler;
        Primitive.BaseColorTexture = Data.BaseColorTexture;
        Primitive.PipelineState = Data.PipelineState;
        for (uint32_t Index = 0; Index < 16; ++Index)
            Primitive.WorldTransform[Index] = Data.WorldTransform[Index];
        Primitive.VertexCount = Data.VertexCount;
        Primitive.IndexCount = Data.IndexCount;
        Primitive.FirstVertex = Data.FirstVertex;
        Primitive.FirstIndex = Data.FirstIndex;
        for (uint32_t Index = 0; Index < 3; ++Index)
            Primitive.BoundsCenter[Index] = Data.BoundsCenter[Index];
        Primitive.BoundsRadius = Data.BoundsRadius;
        Primitive.VisibilityMask = Data.VisibilityMask;
        Primitive.bHasBounds = Data.bHasBounds;
        Primitive.bVisible = Data.bVisible;

        const uint64_t ComponentId = Component->GetUniqueID();
        int32_t RegisteredIndex = -1;
        for (int32_t Index = 0; Index < RegisteredPrimitiveComponentIds.Num(); ++Index)
        {
            if (RegisteredPrimitiveComponentIds[Index] == ComponentId)
            {
                RegisteredIndex = Index;
                break;
            }
        }

        if (RegisteredIndex >= 0)
        {
            Scene->UpdatePrimitive(
                RegisteredPrimitiveIds[RegisteredIndex],
                Primitive);
        }
        else
        {
            const uint64_t PrimitiveId = Scene->AddPrimitive(Primitive);
            if (PrimitiveId != 0)
            {
                RegisteredPrimitiveComponentIds.Add(ComponentId);
                RegisteredPrimitiveIds.Add(PrimitiveId);
            }
        }
    }

    // Remove registrations for components destroyed or detached since the previous
    // world tick. Stable object IDs keep the registry independent from dead pointers.
    for (int32_t Index = RegisteredPrimitiveComponentIds.Num() - 1; Index >= 0; --Index)
    {
        if (CurrentComponentIds.Contains(RegisteredPrimitiveComponentIds[Index]))
            continue;

        Scene->RemovePrimitive(RegisteredPrimitiveIds[Index]);
        RegisteredPrimitiveComponentIds.RemoveAt(Index);
        RegisteredPrimitiveIds.RemoveAt(Index);
    }
}

void RWorld::ClearScenePrimitives()
{
    if (Scene.IsValid())
        for (uint64_t PrimitiveId : RegisteredPrimitiveIds)
            Scene->RemovePrimitive(PrimitiveId);

    RegisteredPrimitiveComponentIds.Empty();
    RegisteredPrimitiveIds.Empty();
}

FScene& RWorld::GetScene() const
{
    return *Scene.Get();
}
