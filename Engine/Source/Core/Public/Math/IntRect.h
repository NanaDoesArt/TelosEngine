#pragma once

#include "Math/IntPoint.h"

// Half-open integer rectangle: Min is inclusive, Max is exclusive. This is the form a
// render target or viewport uses; converting to a width/height pair happens only at the
// backend boundary.
struct FIntRect
{
    FIntPoint Min;
    FIntPoint Max;

    constexpr FIntRect() = default;
    constexpr FIntRect(const FIntPoint& InMin, const FIntPoint& InMax)
        : Min(InMin), Max(InMax)
    {
    }

    constexpr FIntRect(int32_t X, int32_t Y, int32_t Width, int32_t Height)
        : Min(X, Y), Max(X + Width, Y + Height)
    {
    }

    constexpr int32_t Width() const { return Max.X - Min.X; }
    constexpr int32_t Height() const { return Max.Y - Min.Y; }
    constexpr bool IsEmpty() const { return Width() <= 0 || Height() <= 0; }

    constexpr bool Contains(const FIntPoint& Point) const
    {
        return Point.X >= Min.X && Point.X < Max.X
            && Point.Y >= Min.Y && Point.Y < Max.Y;
    }

    constexpr bool operator==(const FIntRect& Other) const
    {
        return Min == Other.Min && Max == Other.Max;
    }

    constexpr bool operator!=(const FIntRect& Other) const
    {
        return !(*this == Other);
    }
};
