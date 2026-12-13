#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "GameFramework/WorldObject.h"
#include "Templates/SmartPointer.h"
#include "World.generated.h"

class RCamera;\nclass FScene;

// A runtime world owns its gameplay objects through the RObject outer hierarchy.
// Configuration metadata describes the source of world defaults; individual world
// instances remain ordinary runtime objects and are not global configuration objects.
RCLASS(config=Engine)
class Engine_API RWorld final : public RObject
{
    GENERATED()

public:
    void BeginPlay();
    void Tick(float DeltaSeconds);

    bool HasBegunPlay() const { return bHasBegunPlay; }

    // Returns the first active camera directly owned by this world.
    RCamera* GetActiveCamera() const;\n    FScene& GetScene() const;

private:
    TUniquePtr<FScene> Scene;\n    bool bHasBegunPlay = false;
};
