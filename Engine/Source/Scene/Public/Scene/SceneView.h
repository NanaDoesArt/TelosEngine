#pragma once

#include "SceneAPI.h"
#include "Math/Color.h"
#include "Math/IntRect.h"

// Immutable-at-submission description of one view into a scene.
//
// Camera transforms and projection matrices will be added with the engine's camera
// and math systems. Keeping viewport and projection settings here avoids making
// Surface or RHI understand scene-camera concepts.
struct Scene_API FSceneView
{
    FIntRect ViewRect;
    FLinearColor BackgroundColor{ 0.07f, 0.09f, 0.12f, 1.0f };

    // Perspective projection parameters, in degrees and render-target units.
    float FieldOfView = 90.0f;
    float NearClipPlane = 0.1f;
    float FarClipPlane = 10000.0f;

    bool IsValid() const
    {
        return !ViewRect.IsEmpty()
            && FieldOfView > 0.0f
            && FieldOfView < 180.0f
            && NearClipPlane > 0.0f
            && FarClipPlane > NearClipPlane;
    }
};
