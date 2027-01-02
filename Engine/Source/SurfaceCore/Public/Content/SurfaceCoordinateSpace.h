#pragma once

#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"

#include <cmath>
#include <cstdint>

// Describes how a Surface-owned logical coordinate space is presented on a
// physical drawable. DensityScale is the platform UI scale; it is independent
// of the physical-to-logical resolution ratio.
struct FSurfaceCoordinateSpace
{
    FIntPoint PhysicalSize = FIntPoint(1280, 720);
    FIntPoint LogicalSize = FIntPoint(1280, 720);
    float DensityScale = 1.0f;

    bool IsValid() const
    {
        return PhysicalSize.X > 0 && PhysicalSize.Y > 0
            && LogicalSize.X > 0 && LogicalSize.Y > 0
            && std::isfinite(DensityScale) && DensityScale > 0.0f;
    }

    FVector2f GetPhysicalToLogicalScale() const
    {
        if (!IsValid()) return FVector2f::ZeroVector;
        return FVector2f(static_cast<float>(LogicalSize.X) / PhysicalSize.X,
            static_cast<float>(LogicalSize.Y) / PhysicalSize.Y);
    }

    FVector2f GetLogicalToPhysicalScale() const
    {
        if (!IsValid()) return FVector2f::ZeroVector;
        return FVector2f(static_cast<float>(PhysicalSize.X) / LogicalSize.X,
            static_cast<float>(PhysicalSize.Y) / LogicalSize.Y);
    }

    FVector2f PhysicalToLogical(const FVector2f& Position) const
    {
        const FVector2f Scale = GetPhysicalToLogicalScale();
        return FVector2f(Position.X * Scale.X, Position.Y * Scale.Y);
    }

    FVector2f LogicalToPhysical(const FVector2f& Position) const
    {
        const FVector2f Scale = GetLogicalToPhysicalScale();
        return FVector2f(Position.X * Scale.X, Position.Y * Scale.Y);
    }

    FIntPoint PhysicalToLogical(const FIntPoint& Position) const
    {
        if (!IsValid()) return FIntPoint();
        return FIntPoint(
            static_cast<int32_t>(static_cast<int64_t>(Position.X) * LogicalSize.X / PhysicalSize.X),
            static_cast<int32_t>(static_cast<int64_t>(Position.Y) * LogicalSize.Y / PhysicalSize.Y));
    }

    FIntPoint LogicalToPhysical(const FIntPoint& Position) const
    {
        if (!IsValid()) return FIntPoint();
        return FIntPoint(
            static_cast<int32_t>(static_cast<int64_t>(Position.X) * PhysicalSize.X / LogicalSize.X),
            static_cast<int32_t>(static_cast<int64_t>(Position.Y) * PhysicalSize.Y / LogicalSize.Y));
    }

    FIntRect PhysicalToLogical(const FIntRect& Rect) const
    {
        const FIntPoint Min = PhysicalToLogical(Rect.Min);
        const FIntPoint Max = PhysicalToLogical(Rect.Max);
        return FIntRect(Min, Max);
    }

    FIntRect LogicalToPhysical(const FIntRect& Rect) const
    {
        const FIntPoint Min = LogicalToPhysical(Rect.Min);
        const FIntPoint Max = LogicalToPhysical(Rect.Max);
        return FIntRect(Min, Max);
    }
};
