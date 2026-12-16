#pragma once

#include "RendererAPI.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include <rtm/matrix4x4f.h>
#include <cstdint>
#include <cmath>
#include <cstring>

// Immutable-at-submission description of one view into a scene.
// Matrices use the engine's canonical convention: left-handed, +X forward,
// +Y right, +Z up, row-vector transforms, and a 0..1 clip-space depth range.
struct Renderer_API FSceneView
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

    // Conservative sphere/frustum test for row-vector, left-handed, zero-to-one
    // clip space. Matrix storage is the four row vectors used to construct RTM's
    // matrix4x4f above.
    bool IntersectsSphere(const float Center[3], float Radius) const
    {
        if (!Center || Radius < 0.0f)
            return false;

        float M[16];
        static_assert(sizeof(ViewProjectionMatrix) == sizeof(M));
        std::memcpy(M, &ViewProjectionMatrix, sizeof(M));
        const float Planes[6][4] = {
            { M[0] + M[3], M[4] + M[7], M[8] + M[11], M[12] + M[15] },
            { M[3] - M[0], M[7] - M[4], M[11] - M[8], M[15] - M[12] },
            { M[1] + M[3], M[5] + M[7], M[9] + M[11], M[13] + M[15] },
            { M[3] - M[1], M[7] - M[5], M[11] - M[9], M[15] - M[13] },
            { M[2], M[6], M[10], M[14] },
            { M[3] - M[2], M[7] - M[6], M[11] - M[10], M[15] - M[14] }
        };

        for (const float* Plane : Planes)
        {
            const float Distance = Plane[0] * Center[0]
                + Plane[1] * Center[1]
                + Plane[2] * Center[2]
                + Plane[3];
            const float NormalLength = std::sqrt(
                Plane[0] * Plane[0] + Plane[1] * Plane[1] + Plane[2] * Plane[2]);
            if (Distance < -Radius * NormalLength)
                return false;
        }
        return true;
    }
};
