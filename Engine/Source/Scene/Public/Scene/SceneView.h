#pragma once

#include "SceneAPI.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include <rtm/matrix4x4f.h>

// Immutable-at-submission description of one view into a scene.
// Matrices use the engine's canonical convention: left-handed, +X forward,
// +Y right, +Z up, row-vector transforms, and a 0..1 clip-space depth range.
struct Scene_API FSceneView
{
    FIntRect ViewRect;
    uint32_t VisibilityMask = 0xffffffffu;
    FLinearColor BackgroundColor{ 0.07f, 0.09f, 0.12f, 1.0f };

    rtm::matrix4x4f ViewMatrix{
        rtm::vector_set(1.0f, 0.0f, 0.0f, 0.0f),
        rtm::vector_set(0.0f, 1.0f, 0.0f, 0.0f),
        rtm::vector_set(0.0f, 0.0f, 1.0f, 0.0f),
        rtm::vector_set(0.0f, 0.0f, 0.0f, 1.0f)
    };
    rtm::matrix4x4f ProjectionMatrix{
        rtm::vector_set(1.0f, 0.0f, 0.0f, 0.0f),
        rtm::vector_set(0.0f, 1.0f, 0.0f, 0.0f),
        rtm::vector_set(0.0f, 0.0f, 1.0f, 0.0f),
        rtm::vector_set(0.0f, 0.0f, 0.0f, 1.0f)
    };
    rtm::matrix4x4f ViewProjectionMatrix{
        rtm::vector_set(1.0f, 0.0f, 0.0f, 0.0f),
        rtm::vector_set(0.0f, 1.0f, 0.0f, 0.0f),
        rtm::vector_set(0.0f, 0.0f, 1.0f, 0.0f),
        rtm::vector_set(0.0f, 0.0f, 0.0f, 1.0f)
    };

    bool IsValid() const
    {
        return !ViewRect.IsEmpty();
    }
};
