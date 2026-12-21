#pragma once

#include "Math/Matrix4x4.h"
#include "Math/Vector3D.h"

#include <algorithm>
#include <cmath>

// Canonical affine transform for engine world-space objects.
//
// Matrices use row vectors: Position * WorldMatrix. Translation is therefore
// stored in row 3 (columns 0..2), and the homogeneous column remains (0,0,0,1).
// Rotation is expressed in degrees (pitch, yaw, roll), matching
// FVector3f::RotateVector. Scale is applied before rotation.
struct FTransform3f
{
    FVector3f Translation{};
    FVector3f RotationDegrees{};
    FVector3f Scale{ 1.0f, 1.0f, 1.0f };

    static FTransform3f Identity()
    {
        return FTransform3f{};
    }

    float GetMaximumAxisScale() const
    {
        const float X = std::abs(Scale.X);
        const float Y = std::abs(Scale.Y);
        const float Z = std::abs(Scale.Z);
        return std::max(X, std::max(Y, Z));
    }

    FMatrix4x4f ToMatrix() const
    {
        const FVector3f XAxis = FVector3f::RotateVector(
            FVector3f(1.0f, 0.0f, 0.0f), RotationDegrees);
        const FVector3f YAxis = FVector3f::RotateVector(
            FVector3f(0.0f, 1.0f, 0.0f), RotationDegrees);
        const FVector3f ZAxis = FVector3f::RotateVector(
            FVector3f(0.0f, 0.0f, 1.0f), RotationDegrees);

        FMatrix4x4f Matrix = FMatrix4x4f::Identity();

        // Each row is one local basis vector transformed into world space.
        // Per-axis scale is applied before rotation, as required by row vectors.
        Matrix.At(0, 0) = XAxis.X * Scale.X;
        Matrix.At(0, 1) = XAxis.Y * Scale.X;
        Matrix.At(0, 2) = XAxis.Z * Scale.X;

        Matrix.At(1, 0) = YAxis.X * Scale.Y;
        Matrix.At(1, 1) = YAxis.Y * Scale.Y;
        Matrix.At(1, 2) = YAxis.Z * Scale.Y;

        Matrix.At(2, 0) = ZAxis.X * Scale.Z;
        Matrix.At(2, 1) = ZAxis.Y * Scale.Z;
        Matrix.At(2, 2) = ZAxis.Z * Scale.Z;

        // Row-vector affine transforms place translation in the final row.
        Matrix.At(3, 0) = Translation.X;
        Matrix.At(3, 1) = Translation.Y;
        Matrix.At(3, 2) = Translation.Z;
        return Matrix;
    }

    FVector3f TransformPosition(const FVector3f& Position) const
    {
        const FVector3f ScaledPosition(
            Position.X * Scale.X,
            Position.Y * Scale.Y,
            Position.Z * Scale.Z);
        return FVector3f::RotateVector(ScaledPosition, RotationDegrees) + Translation;
    }

    FVector3f TransformVector(const FVector3f& Vector) const
    {
        const FVector3f ScaledVector(
            Vector.X * Scale.X,
            Vector.Y * Scale.Y,
            Vector.Z * Scale.Z);
        return FVector3f::RotateVector(ScaledVector, RotationDegrees);
    }
};
