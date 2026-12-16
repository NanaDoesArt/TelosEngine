#pragma once

#include <cstdint>

// Integer screen/window coordinate. UI coordinates may be fractional; render-target
// coordinates are integral pixels, which is what this type describes.
struct FIntPoint
{
    int32_t X = 0;
    int32_t Y = 0;

    constexpr FIntPoint() = default;
    constexpr FIntPoint(int32_t InX, int32_t InY)
        : X(InX), Y(InY)
    {
    }

    constexpr FIntPoint operator+(const FIntPoint& Other) const
    {
        return FIntPoint(X + Other.X, Y + Other.Y);
    }

    constexpr FIntPoint operator-(const FIntPoint& Other) const
    {
        return FIntPoint(X - Other.X, Y - Other.Y);
    }

    constexpr bool operator==(const FIntPoint& Other) const
    {
        return X == Other.X && Y == Other.Y;
    }

    constexpr bool operator!=(const FIntPoint& Other) const
    {
        return !(*this == Other);
    }
};
