#pragma once

#include <cstdint>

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
