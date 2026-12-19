#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/PrimitiveComponent.h"

#include "MeshComponent.generated.h"

// Base for components that present a mesh through the primitive pipeline
// (the engine equivalent of UMeshComponent). Concrete subclasses supply the
// mesh asset and material state.
RCLASS(Abstract)
class Engine_API WMeshComponent : public WPrimitiveComponent
{
    GENERATED()

public:
    WMeshComponent() = default;
};
