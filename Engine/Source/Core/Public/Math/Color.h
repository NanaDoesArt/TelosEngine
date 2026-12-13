#pragma once

#include <algorithm>
#include <cstdint>

// Linear (not sRGB-encoded) color used by rendering APIs and scene code. Platform and
// backend code converts to its own packed representation at the boundary.
struct FLinearColor
{
    float R = 0.0f;
    float G = 0.0f;
    float B = 0.0f;
    float A = 1.0f;

    constexpr FLinearColor() = default;
    constexpr FLinearColor(float InR, float InG, float InB, float InA = 1.0f)
        : R(InR), G(InG), B(InB), A(InA)
    {
    }

    static const FLinearColor Black;
    static const FLinearColor White;
    static const FLinearColor Transparent;
    static const FLinearColor Red;
    static const FLinearColor Green;
    static const FLinearColor Blue;
};

inline const FLinearColor FLinearColor::Black(0.0f, 0.0f, 0.0f, 1.0f);
inline const FLinearColor FLinearColor::White(1.0f, 1.0f, 1.0f, 1.0f);
inline const FLinearColor FLinearColor::Transparent(0.0f, 0.0f, 0.0f, 0.0f);
inline const FLinearColor FLinearColor::Red(1.0f, 0.0f, 0.0f, 1.0f);
inline const FLinearColor FLinearColor::Green(0.0f, 1.0f, 0.0f, 1.0f);
inline const FLinearColor FLinearColor::Blue(0.0f, 0.0f, 1.0f, 1.0f);

// 8-bit color used for CPU-side image data such as render-target readback.
struct FColor
{
    uint8_t R = 0;
    uint8_t G = 0;
    uint8_t B = 0;
    uint8_t A = 255;

    constexpr FColor() = default;
    constexpr FColor(uint8_t InR, uint8_t InG, uint8_t InB, uint8_t InA = 255)
        : R(InR), G(InG), B(InB), A(InA)
    {
    }

    static FColor FromLinearColor(const FLinearColor& Color)
    {
        auto ToByte = [](float Value)
        {
            const float Clamped = std::min(std::max(Value, 0.0f), 1.0f);
            return static_cast<uint8_t>(Clamped * 255.0f + 0.5f);
        };

        return FColor(
            ToByte(Color.R),
            ToByte(Color.G),
            ToByte(Color.B),
            ToByte(Color.A));
    }
};
