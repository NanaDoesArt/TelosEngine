#include "GameFramework/World.h"

#include "Application/ApplicationEvent.h"
#include "GameFramework/Camera.h"
#include "Renderer/Scene.h"

RWorld::RWorld()
    : Scene(MakeUnique<FScene>())
{
}

RWorld::~RWorld() = default;

void RWorld::BeginPlay()
{
    if (bHasBegunPlay)
        return;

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

WCameraComponent* RWorld::GetActiveCamera() const
{
    for (RObject* Object : GetChildren())
    {
        WObject* WorldObject = Cast<WObject>(Object);
        if (!WorldObject)
            continue;

        if (WCameraComponent* Camera = WorldObject->GetComponent<WCameraComponent>())
            if (Camera->IsActive())
                return Camera;
    }
    return nullptr;
}

FScene& RWorld::GetScene() const
{
    return *Scene.Get();
}
