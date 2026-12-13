#include "GameFramework/World.h"

#include "GameFramework/Camera.h"
#include "Scene/Scene.h"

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

RCamera* RWorld::GetActiveCamera() const
{
    for (RObject* Object : GetChildren())
        if (RCamera* Camera = Cast<RCamera>(Object))
            if (Camera->IsActive())
                return Camera;

    return nullptr;
}

FScene& RWorld::GetScene() const
{
    return *Scene.Get();
}
