#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "GameFramework/WorldObject.h"
#include "Templates/SmartPointer.h"
#include "World.generated.h"

class WCamera;
class FScene;
class FSceneViewport;
class RDefaultEngine;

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
    WCamera* GetActiveCamera() const;

private:
    friend class FSceneViewport;
    friend class RDefaultEngine;
    FScene& GetScene() const;

    TUniquePtr<FScene> Scene;
    bool bHasBegunPlay = false;
};

// The engine's default active gameplay world. Contextual code should prefer
// WObject::GetWorld() when multiple worlds may exist (editor, preview, PIE, etc.).
extern Engine_API RWorld* GWorld;
