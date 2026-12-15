#include "GameFramework/World.h"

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

    // Resolve each child by its stable object ID immediately before calling it.
    // BeginPlay may destroy siblings or create additional world objects.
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
            // A removed child may have been the last unprocessed entry. Re-scan
            // once; the loop exits when every currently-owned child was visited.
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
        // A previous Tick may have destroyed this child or one of its siblings.
        RObject* Object = FObjectRegistry::Get().FindInstance(ObjectID);
        if (WObject* WorldObject = Cast<WObject>(Object))
            WorldObject->Tick(DeltaSeconds);
    }
}

WCamera* RWorld::GetActiveCamera() const
{
    for (RObject* Object : GetChildren())
        if (WCamera* Camera = Cast<WCamera>(Object))
            if (Camera->IsActive())
                return Camera;

    return nullptr;
}

FScene& RWorld::GetScene() const
{
    return *Scene.Get();
}
