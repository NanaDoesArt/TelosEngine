#include "GameFramework/World.h"

void RWorld::BeginPlay()
{
    if (bHasBegunPlay)
        return;

    bHasBegunPlay = true;

    // Snapshot the child list: BeginPlay implementations may create or destroy
    // objects, which must not invalidate this traversal.
    const TArray<RObject*> Objects = GetChildren();
    for (RObject* Object : Objects)
        if (WObject* WorldObject = Cast<WObject>(Object))
            WorldObject->BeginPlay();
}

void RWorld::Tick(float DeltaSeconds)
{
    if (!bHasBegunPlay)
        return;

    const TArray<RObject*> Objects = GetChildren();
    for (RObject* Object : Objects)
        if (WObject* WorldObject = Cast<WObject>(Object))
            WorldObject->Tick(DeltaSeconds);
}
