#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "GameFramework/WorldObject.h"
#include "Templates/SmartPointer.h"
#include "World.generated.h"

class RCamera;
class FScene;
class FSceneViewport;

// A runtime world owns gameplay objects and its renderer-facing scene.
// Config metadata supplies defaults; each world instance remains runtime state.
RCLASS(config=Engine)
class Engine_API RWorld final : public RObject
{
    GENERATED()

public:
    RWorld();
    ~RWorld() override;

    void BeginPlay();
    void Tick(float DeltaSeconds);

    bool HasBegunPlay() const { return bHasBegunPlay; }
    RCamera* GetActiveCamera() const;
private:
    friend class FSceneViewport;
    FScene& GetScene() const;

    TUniquePtr<FScene> Scene;
    bool bHasBegunPlay = false;
};
