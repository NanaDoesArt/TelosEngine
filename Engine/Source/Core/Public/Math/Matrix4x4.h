#pragma once

#include "Math/Vector3D.h"

#include <cstdint>
#include <cmath>

// Row-major 4x4 matrix using the engine's row-vector transform convention.
// The contiguous 16-float representation is also the shader upload layout.
struct FMatrix4x4f
{
    float Values[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    constexpr float& At(uint32_t Row, uint32_t Column)
    {
        return Values[Row * 4u + Column];
    }

    constexpr float At(uint32_t Row, uint32_t Column) const
    {
        return Values[Row * 4u + Column];
    }

    constexpr float* GetData() { return Values; }
    constexpr const float* GetData() const { return Values; }

    static constexpr FMatrix4x4f Identity()
    {
        return FMatrix4x4f{};
    }

    // A row-vector affine matrix has no projective terms and keeps homogeneous W.
    bool IsAffine(float Tolerance = 1.0e-6f) const
    {
        return std::abs(At(0, 3)) <= Tolerance
            && std::abs(At(1, 3)) <= Tolerance
            && std::abs(At(2, 3)) <= Tolerance
            && std::abs(At(3, 3) - 1.0f) <= Tolerance;
    }

    FVector3f TransformPosition(const FVector3f& Position) const
    {
        const float X = Position.X * At(0, 0)
            + Position.Y * At(1, 0) + Position.Z * At(2, 0) + At(3, 0);
        const float Y = Position.X * At(0, 1)
            + Position.Y * At(1, 1) + Position.Z * At(2, 1) + At(3, 1);
        const float Z = Position.X * At(0, 2)
            + Position.Y * At(1, 2) + Position.Z * At(2, 2) + At(3, 2);
        const float W = Position.X * At(0, 3)
            + Position.Y * At(1, 3) + Position.Z * At(2, 3) + At(3, 3);

        if (std::abs(W) > 1.0e-6f && std::abs(W - 1.0f) > 1.0e-6f)
            return FVector3f(X / W, Y / W, Z / W);
        return FVector3f(X, Y, Z);
    }

    FVector3f TransformVector(const FVector3f& Vector) const
    {
        return FVector3f(
            Vector.X * At(0, 0) + Vector.Y * At(1, 0) + Vector.Z * At(2, 0),
            Vector.X * At(0, 1) + Vector.Y * At(1, 1) + Vector.Z * At(2, 1),
            Vector.X * At(0, 2) + Vector.Y * At(1, 2) + Vector.Z * At(2, 2));
    }

    friend constexpr FMatrix4x4f operator*(
        const FMatrix4x4f& Left,
        const FMatrix4x4f& Right)
    {
        FMatrix4x4f Result{};
        for (uint32_t Row = 0; Row < 4; ++Row)
        {
            for (uint32_t Column = 0; Column < 4; ++Column)
            {
                Result.At(Row, Column) = 0.0f;
                for (uint32_t Inner = 0; Inner < 4; ++Inner)
                    Result.At(Row, Column) += Left.At(Row, Inner) * Right.At(Inner, Column);
            }
        }
        return Result;
    }
};
