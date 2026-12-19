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
#include "Renderer/Scene.h"

RWorld::RWorld()
    : Scene(MakeUnique<FScene>()), Subsystems(this)
{
}

RWorld::~RWorld() = default;

void RWorld::BeginDestroy()
{
    FThreadContext::CheckGameThread("RWorld::BeginDestroy");

    ClearGameRule();
    DeinitializeSubsystems();

    // RObject destroys children in its base destructor, which runs only after
    // RWorld members have been destroyed. Destroy them here while the World scene
    // and registration arrays are still alive, so components can unregister safely.
    DestroyChildren();
    ClearScenePrimitives();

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

    // Primitive registration and render-state changes are propagated by component
    // lifecycle callbacks and setters. No discovery pass is required during Tick.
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

namespace
{
    FScenePrimitive MakeScenePrimitive(const FPrimitiveComponentRenderData& Data)
    {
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
        return Primitive;
    }
}

void RWorld::RegisterPrimitiveComponent(WPrimitiveComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::RegisterPrimitiveComponent");
    if (!Scene.IsValid())
        return;

    const uint64_t ComponentId = Component.GetUniqueID();
    for (int32_t Index = 0; Index < RegisteredPrimitiveComponentIds.Num(); ++Index)
    {
        if (RegisteredPrimitiveComponentIds[Index] == ComponentId)
        {
            UpdatePrimitiveComponent(Component);
            return;
        }
    }

    const uint64_t PrimitiveId = Scene->AddPrimitive(MakeScenePrimitive(Component.GetRenderData()));
    if (PrimitiveId == 0)
    {
        TELOS_LOG(LogCore, Error,
            "[World] Failed to register primitive component {} with the renderer scene.",
            ComponentId);
        return;
    }

    RegisteredPrimitiveComponentIds.Add(ComponentId);
    RegisteredPrimitiveIds.Add(PrimitiveId);
}

void RWorld::UpdatePrimitiveComponent(WPrimitiveComponent& Component)
{
    FThreadContext::CheckGameThread("RWorld::UpdatePrimitiveComponent");
    if (!Scene.IsValid())
        return;

    const uint64_t ComponentId = Component.GetUniqueID();
    for (int32_t Index = 0; Index < RegisteredPrimitiveComponentIds.Num(); ++Index)
    {
        if (RegisteredPrimitiveComponentIds[Index] != ComponentId)
            continue;

        Scene->UpdatePrimitive(
            RegisteredPrimitiveIds[Index],
            MakeScenePrimitive(Component.GetRenderData()));
        return;
    }

    // A state change can arrive before registration when a component is still
    // finishing setup. Registering here is idempotent.
    RegisterPrimitiveComponent(Component);
}

void RWorld::UnregisterPrimitiveComponent(uint64_t ComponentId)
{
    FThreadContext::CheckGameThread("RWorld::UnregisterPrimitiveComponent");
    if (!Scene.IsValid())
        return;

    for (int32_t Index = RegisteredPrimitiveComponentIds.Num() - 1; Index >= 0; --Index)
    {
        if (RegisteredPrimitiveComponentIds[Index] != ComponentId)
            continue;

        Scene->RemovePrimitive(RegisteredPrimitiveIds[Index]);
        RegisteredPrimitiveComponentIds.RemoveAt(Index);
        RegisteredPrimitiveIds.RemoveAt(Index);
        return;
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
