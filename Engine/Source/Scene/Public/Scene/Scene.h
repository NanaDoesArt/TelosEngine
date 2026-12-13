#pragma once

#include "SceneAPI.h"

// Renderer-facing representation of a world's renderable state.
// It is owned by RWorld, but contains no RObject or gameplay-module dependencies.
class Scene_API FScene
{
public:
    FScene() = default;
    ~FScene() = default;

    FScene(const FScene&) = delete;
    FScene& operator=(const FScene&) = delete;
};
