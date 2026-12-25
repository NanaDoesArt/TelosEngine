#include "Engine/StaticMesh.h"

#include "Async/ThreadContext.h"
#include "Serialization.h"
#include "Logging/Log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr uint32_t MaxMeshBufferBytes = 512u * 1024u * 1024u;

    uint32_t GetVertexFormatSize(ERenderVertexFormat Format)
    {
        switch (Format)
        {
        case ERenderVertexFormat::Float1: return 4;
        case ERenderVertexFormat::Float2: return 8;
        case ERenderVertexFormat::Float3: return 12;
        case ERenderVertexFormat::Float4: return 16;
        case ERenderVertexFormat::UInt8x4:
        case ERenderVertexFormat::UNorm8x4:
        case ERenderVertexFormat::Int16x2:
        case ERenderVertexFormat::SNorm16x2:
            return 4;
        case ERenderVertexFormat::Float16x4:
        case ERenderVertexFormat::UNorm16x4:
        case ERenderVertexFormat::Int16x4:
        case ERenderVertexFormat::SNorm16x4:
            return 8;
        case ERenderVertexFormat::Float16x2:
        case ERenderVertexFormat::UNorm16x2:
        case ERenderVertexFormat::SNorm8x4:
            return 4;
        case ERenderVertexFormat::Float16x3:
            // NRI exposes RGBA16_SFLOAT but not RGB16_SFLOAT. Float16x3 is
            // represented as three logical components in an eight-byte fetch.
            return 8;
        default:
            return 0;
        }
    }

    bool IsValidVertexLayout(const FRenderVertexLayout& Layout)
    {
        if (!Layout.IsValid())
            return false;

        for (uint8_t Index = 0; Index < Layout.AttributeCount; ++Index)
        {
            const FRenderVertexAttribute& Attribute = Layout.Attributes[Index];
            if (static_cast<uint8_t>(Attribute.Element)
                    > static_cast<uint8_t>(ERenderVertexElement::BlendWeights)
                || static_cast<uint8_t>(Attribute.Format)
                    > static_cast<uint8_t>(ERenderVertexFormat::SNorm8x4))
                return false;

            const uint32_t AttributeSize = GetVertexFormatSize(Attribute.Format);
            if (AttributeSize == 0
                || static_cast<uint32_t>(Attribute.Offset) + AttributeSize > Layout.Stride)
                return false;

            for (uint8_t Previous = 0; Previous < Index; ++Previous)
                if (Layout.Attributes[Previous].Element == Attribute.Element)
                    return false;
        }
        return true;
    }

    bool ValidateIndexData(
        const TArray<uint8_t>& Data,
        uint32_t IndexCount,
        bool b32BitIndices,
        uint32_t VertexCount)
    {
        if (IndexCount == 0)
            return Data.IsEmpty();

        const uint32_t IndexStride = b32BitIndices
            ? static_cast<uint32_t>(sizeof(uint32_t))
            : static_cast<uint32_t>(sizeof(uint16_t));
        const uint64_t ExpectedSize =
            static_cast<uint64_t>(IndexCount) * IndexStride;
        if (ExpectedSize != static_cast<uint64_t>(Data.Num())
            || ExpectedSize > MaxMeshBufferBytes)
            return false;

        for (uint32_t Index = 0; Index < IndexCount; ++Index)
        {
            uint32_t Value = 0;
            if (b32BitIndices)
            {
                std::memcpy(&Value,
                    Data.GetData() + static_cast<std::size_t>(Index) * IndexStride,
                    sizeof(uint32_t));
            }
            else
            {
                uint16_t SmallValue = 0;
                std::memcpy(&SmallValue,
                    Data.GetData() + static_cast<std::size_t>(Index) * IndexStride,
                    sizeof(uint16_t));
                Value = SmallValue;
            }
            if (Value >= VertexCount)
                return false;
        }
        return true;
    }

    uint16_t FloatToHalf(float Value)
    {
        uint32_t Bits = 0;
        std::memcpy(&Bits, &Value, sizeof(Bits));
        const uint32_t Sign = (Bits >> 16) & 0x8000u;
        const uint32_t Exponent = (Bits >> 23) & 0xffu;
        uint32_t Mantissa = Bits & 0x7fffffu;

        if (Exponent == 0xffu)
            return static_cast<uint16_t>(Sign | (Mantissa ? 0x7e00u : 0x7c00u));

        int32_t HalfExponent = static_cast<int32_t>(Exponent) - 127 + 15;
        if (HalfExponent >= 31)
            return static_cast<uint16_t>(Sign | 0x7c00u);

        if (HalfExponent <= 0)
        {
            if (HalfExponent < -10)
                return static_cast<uint16_t>(Sign);

            Mantissa |= 0x800000u;
            const uint32_t Shift = static_cast<uint32_t>(14 - HalfExponent);
            uint32_t Rounded = Mantissa >> Shift;
            const uint32_t Remainder = Mantissa & ((1u << Shift) - 1u);
            const uint32_t Halfway = 1u << (Shift - 1u);
            if (Remainder > Halfway || (Remainder == Halfway && (Rounded & 1u)))
                ++Rounded;
            return static_cast<uint16_t>(Sign | Rounded);
        }

        uint32_t RoundedMantissa = Mantissa >> 13;
        const uint32_t Remainder = Mantissa & 0x1fffu;
        if (Remainder > 0x1000u || (Remainder == 0x1000u && (RoundedMantissa & 1u)))
        {
            ++RoundedMantissa;
            if (RoundedMantissa == 0x400u)
            {
                RoundedMantissa = 0;
                ++HalfExponent;
                if (HalfExponent >= 31)
                    return static_cast<uint16_t>(Sign | 0x7c00u);
            }
        }

        return static_cast<uint16_t>(
            Sign | (static_cast<uint32_t>(HalfExponent) << 10) | RoundedMantissa);
    }

    float HalfToFloat(uint16_t Value)
    {
        const uint32_t Sign = static_cast<uint32_t>(Value & 0x8000u) << 16;
        uint32_t Exponent = (Value >> 10) & 0x1fu;
        uint32_t Mantissa = Value & 0x03ffu;
        uint32_t Bits = 0;

        if (Exponent == 0)
        {
            if (Mantissa == 0)
            {
                Bits = Sign;
            }
            else
            {
                int32_t NormalizedExponent = -14;
                while ((Mantissa & 0x0400u) == 0)
                {
                    Mantissa <<= 1;
                    --NormalizedExponent;
                }
                Mantissa &= 0x03ffu;
                Bits = Sign
                    | (static_cast<uint32_t>(NormalizedExponent + 127) << 23)
                    | (Mantissa << 13);
            }
        }
        else if (Exponent == 31)
        {
            Bits = Sign | 0x7f800000u | (Mantissa << 13);
        }
        else
        {
            Exponent = Exponent - 15u + 127u;
            Bits = Sign | (Exponent << 23) | (Mantissa << 13);
        }

        float Result = 0.0f;
        std::memcpy(&Result, &Bits, sizeof(Result));
        return Result;
    }

    struct FVertexAttributePacking
    {
        ERenderVertexFormat Format = ERenderVertexFormat::Float3;
        uint16_t Offset = 0;
        uint32_t SourceSize = 0;
        uint32_t DestinationSize = 0;
    };

    bool OptimizeVertexStream(
        const FRenderVertexLayout& SourceLayout,
        const TArray<uint8_t>& SourceData,
        uint32_t VertexCount,
        FRenderVertexLayout& OutLayout,
        TArray<uint8_t>& OutData,
        bool& bOutChanged)
    {
        bOutChanged = false;
        OutLayout = SourceLayout;
        OutData.Empty();

        FVertexAttributePacking Packing[FRenderVertexLayout::MaxAttributes]{};
        uint32_t Cursor = 0;
        constexpr float HalfFloatErrorTolerance = 0.0005f;

        for (uint8_t AttributeIndex = 0;
            AttributeIndex < SourceLayout.AttributeCount;
            ++AttributeIndex)
        {
            const FRenderVertexAttribute& SourceAttribute =
                SourceLayout.Attributes[AttributeIndex];
            FVertexAttributePacking& Plan = Packing[AttributeIndex];
            Plan.Format = SourceAttribute.Format;
            Plan.SourceSize = GetVertexFormatSize(SourceAttribute.Format);
            Plan.DestinationSize = Plan.SourceSize;

            if (SourceAttribute.Format == ERenderVertexFormat::Float2
                && (SourceAttribute.Element == ERenderVertexElement::TexCoord0
                    || SourceAttribute.Element == ERenderVertexElement::TexCoord1))
            {
                bool bCanPack = true;
                for (uint32_t VertexIndex = 0; VertexIndex < VertexCount && bCanPack; ++VertexIndex)
                {
                    const float* Components = reinterpret_cast<const float*>(
                        SourceData.GetData()
                        + static_cast<std::size_t>(VertexIndex) * SourceLayout.Stride
                        + SourceAttribute.Offset);
                    for (uint32_t Component = 0; Component < 2; ++Component)
                    {
                        if (!std::isfinite(Components[Component]))
                        {
                            bCanPack = false;
                            break;
                        }
                        const float RoundTrip = HalfToFloat(FloatToHalf(Components[Component]));
                        if (std::abs(RoundTrip - Components[Component]) > HalfFloatErrorTolerance)
                        {
                            bCanPack = false;
                            break;
                        }
                    }
                }
                if (bCanPack)
                {
                    Plan.Format = ERenderVertexFormat::Float16x2;
                    Plan.DestinationSize = 4;
                }
            }
            else if (SourceAttribute.Format == ERenderVertexFormat::Float3
                && (SourceAttribute.Element == ERenderVertexElement::Position
                    || SourceAttribute.Element == ERenderVertexElement::Normal
                    || SourceAttribute.Element == ERenderVertexElement::Tangent
                    || SourceAttribute.Element == ERenderVertexElement::Bitangent))
            {
                if (SourceAttribute.Element == ERenderVertexElement::Position)
                {
                    bool bCanPack = true;
                    for (uint32_t VertexIndex = 0; VertexIndex < VertexCount && bCanPack; ++VertexIndex)
                    {
                        const float* Components = reinterpret_cast<const float*>(
                            SourceData.GetData()
                            + static_cast<std::size_t>(VertexIndex) * SourceLayout.Stride
                            + SourceAttribute.Offset);
                        for (uint32_t Component = 0; Component < 3; ++Component)
                        {
                            if (!std::isfinite(Components[Component]))
                            {
                                bCanPack = false;
                                break;
                            }
                            const float RoundTrip = HalfToFloat(FloatToHalf(Components[Component]));
                            if (std::abs(RoundTrip - Components[Component]) > HalfFloatErrorTolerance)
                            {
                                bCanPack = false;
                                break;
                            }
                        }
                    }
                    if (bCanPack)
                    {
                        Plan.Format = ERenderVertexFormat::Float16x4;
                        Plan.DestinationSize = 8;
                    }
                }
                else
                {
                    bool bCanPack = true;
                    for (uint32_t VertexIndex = 0; VertexIndex < VertexCount && bCanPack; ++VertexIndex)
                    {
                        const float* Components = reinterpret_cast<const float*>(
                            SourceData.GetData()
                            + static_cast<std::size_t>(VertexIndex) * SourceLayout.Stride
                            + SourceAttribute.Offset);
                        for (uint32_t Component = 0; Component < 3; ++Component)
                        {
                            if (!std::isfinite(Components[Component])
                                || Components[Component] < -1.0f
                                || Components[Component] > 1.0f)
                            {
                                bCanPack = false;
                                break;
                            }
                        }
                    }
                    if (bCanPack)
                    {
                        Plan.Format = ERenderVertexFormat::SNorm16x4;
                        Plan.DestinationSize = 8;
                    }
                }
            }
            else if (SourceAttribute.Format == ERenderVertexFormat::Float4
                && SourceAttribute.Element == ERenderVertexElement::Color0)
            {
                bool bCanPack = true;
                for (uint32_t VertexIndex = 0; VertexIndex < VertexCount && bCanPack; ++VertexIndex)
                {
                    const float* Components = reinterpret_cast<const float*>(
                        SourceData.GetData()
                        + static_cast<std::size_t>(VertexIndex) * SourceLayout.Stride
                        + SourceAttribute.Offset);
                    for (uint32_t Component = 0; Component < 4; ++Component)
                    {
                        if (!std::isfinite(Components[Component])
                            || Components[Component] < 0.0f
                            || Components[Component] > 1.0f)
                        {
                            bCanPack = false;
                            break;
                        }
                    }
                }
                if (bCanPack)
                {
                    Plan.Format = ERenderVertexFormat::UNorm8x4;
                    Plan.DestinationSize = 4;
                }
            }

            if (Plan.SourceSize == 0 || Cursor > UINT16_MAX - Plan.DestinationSize)
                return false;

            // Two-byte formats are naturally aligned to two bytes. The final
            // stride is rounded to four bytes for conservative backend support.
            if (Plan.DestinationSize >= 2 && (Cursor & 1u))
                ++Cursor;
            Plan.Offset = static_cast<uint16_t>(Cursor);
            OutLayout.Attributes[AttributeIndex].Format = Plan.Format;
            OutLayout.Attributes[AttributeIndex].Offset = Plan.Offset;
            Cursor += Plan.DestinationSize;
            bOutChanged = bOutChanged || Plan.Format != SourceAttribute.Format;
        }

        Cursor = (Cursor + 3u) & ~3u;
        if (Cursor == 0 || Cursor > UINT16_MAX)
            return false;
        OutLayout.Stride = static_cast<uint16_t>(Cursor);
        if (!bOutChanged)
            return true;

        const uint64_t OutputBytes =
            static_cast<uint64_t>(OutLayout.Stride) * VertexCount;
        if (OutputBytes == 0 || OutputBytes > MaxMeshBufferBytes
            || OutputBytes > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        {
            return false;
        }

        OutData.SetNum(static_cast<int32_t>(OutputBytes));
        for (uint32_t VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
        {
            const uint8_t* SourceVertex =
                SourceData.GetData() + static_cast<std::size_t>(VertexIndex) * SourceLayout.Stride;
            uint8_t* DestinationVertex =
                OutData.GetData() + static_cast<std::size_t>(VertexIndex) * OutLayout.Stride;

            for (uint8_t AttributeIndex = 0;
                AttributeIndex < SourceLayout.AttributeCount;
                ++AttributeIndex)
            {
                const FRenderVertexAttribute& SourceAttribute =
                    SourceLayout.Attributes[AttributeIndex];
                const FVertexAttributePacking& Plan = Packing[AttributeIndex];
                const uint8_t* Source =
                    SourceVertex + SourceAttribute.Offset;
                uint8_t* Destination =
                    DestinationVertex + Plan.Offset;

                if (Plan.Format == SourceAttribute.Format)
                {
                    std::memcpy(Destination, Source, Plan.SourceSize);
                }
                else if (Plan.Format == ERenderVertexFormat::Float16x2)
                {
                    const float* Components = reinterpret_cast<const float*>(Source);
                    const uint16_t Packed[2] = {
                        FloatToHalf(Components[0]), FloatToHalf(Components[1])
                    };
                    std::memcpy(Destination, Packed, sizeof(Packed));
                }
                else if (Plan.Format == ERenderVertexFormat::Float16x4)
                {
                    const float* Components = reinterpret_cast<const float*>(Source);
                    const uint16_t Packed[4] = {
                        FloatToHalf(Components[0]), FloatToHalf(Components[1]),
                        FloatToHalf(Components[2]), FloatToHalf(1.0f)
                    };
                    std::memcpy(Destination, Packed, sizeof(Packed));
                }
                else if (Plan.Format == ERenderVertexFormat::SNorm16x4)
                {
                    const float* Components = reinterpret_cast<const float*>(Source);
                    const int16_t Packed[4] = {
                        static_cast<int16_t>(std::lround(Components[0] * 32767.0f)),
                        static_cast<int16_t>(std::lround(Components[1] * 32767.0f)),
                        static_cast<int16_t>(std::lround(Components[2] * 32767.0f)),
                        32767
                    };
                    std::memcpy(Destination, Packed, sizeof(Packed));
                }
                else if (Plan.Format == ERenderVertexFormat::UNorm8x4)
                {
                    const float* Components = reinterpret_cast<const float*>(Source);
                    for (uint32_t Component = 0; Component < 4; ++Component)
                    {
                        Destination[Component] = static_cast<uint8_t>(
                            std::lround(Components[Component] * 255.0f));
                    }
                }
            }
        }
        return true;
    }

    struct FDrawIndexedIndirectArguments
    {
        uint32_t IndexCount = 0;
        uint32_t InstanceCount = 1;
        uint32_t FirstIndex = 0;
        int32_t VertexOffset = 0;
        uint32_t FirstInstance = 0;
    };
    static_assert(sizeof(FDrawIndexedIndirectArguments) == 20);

    bool ReadSourceIndex(
        const TArray<uint8_t>& SourceIndices,
        uint32_t Index,
        bool b32BitIndices,
        uint32_t& OutValue)
    {
        const uint32_t Stride = b32BitIndices ? 4u : 2u;
        const uint64_t Offset = static_cast<uint64_t>(Index) * Stride;
        if (Offset + Stride > static_cast<uint64_t>(SourceIndices.Num()))
            return false;

        if (b32BitIndices)
        {
            std::memcpy(&OutValue, SourceIndices.GetData() + Offset, sizeof(uint32_t));
        }
        else
        {
            uint16_t SmallValue = 0;
            std::memcpy(&SmallValue, SourceIndices.GetData() + Offset, sizeof(uint16_t));
            OutValue = SmallValue;
        }
        return true;
    }

    bool Build16BitTiledGeometry(
        const FRenderVertexLayout& Layout,
        const TArray<uint8_t>& SourceVertices,
        uint32_t SourceVertexCount,
        const TArray<uint8_t>& SourceIndices,
        uint32_t SourceIndexCount,
        bool bSourceIndices32Bit,
        TArray<uint8_t>& OutVertices,
        TArray<uint8_t>& OutIndices,
        TArray<FDrawIndexedIndirectArguments>& OutDrawArguments,
        uint32_t& OutVertexCount)
    {
        OutVertices.Empty();
        OutIndices.Empty();
        OutDrawArguments.Empty();
        OutVertexCount = 0;

        if (SourceIndexCount == 0 || (SourceIndexCount % 3) != 0
            || !Layout.IsValid() || Layout.Stride == 0)
        {
            return false;
        }

        const uint32_t Stride = Layout.Stride;
        const uint64_t VertexBytes = static_cast<uint64_t>(Stride) * SourceVertexCount;
        const uint64_t IndexBytes = static_cast<uint64_t>(SourceIndexCount)
            * (bSourceIndices32Bit ? sizeof(uint32_t) : sizeof(uint16_t));
        if (VertexBytes != static_cast<uint64_t>(SourceVertices.Num())
            || IndexBytes != static_cast<uint64_t>(SourceIndices.Num()))
        {
            return false;
        }

        std::vector<uint8_t> TiledVertices;
        std::vector<uint16_t> TiledIndices;
        std::vector<FDrawIndexedIndirectArguments> DrawArguments;
        TiledVertices.reserve(SourceVertices.Num());
        TiledIndices.reserve(SourceIndexCount);
        DrawArguments.reserve(256);

        std::unordered_map<uint32_t, uint16_t> VertexRemap;
        VertexRemap.reserve(65536);

        uint32_t TileFirstIndex = 0;
        uint32_t TileFirstVertex = 0;

        const auto FinishTile = [&]()
        {
            const uint32_t TileIndexCount =
                static_cast<uint32_t>(TiledIndices.size()) - TileFirstIndex;
            if (TileIndexCount == 0)
                return;

            FDrawIndexedIndirectArguments& Args = DrawArguments.emplace_back();
            Args.IndexCount = TileIndexCount;
            Args.InstanceCount = 1;
            Args.FirstIndex = TileFirstIndex;
            Args.VertexOffset = static_cast<int32_t>(TileFirstVertex);
            Args.FirstInstance = 0;

            TileFirstIndex = static_cast<uint32_t>(TiledIndices.size());
            TileFirstVertex = static_cast<uint32_t>(TiledVertices.size() / Stride);
            VertexRemap.clear();
        };

        for (uint32_t FirstIndex = 0; FirstIndex < SourceIndexCount; FirstIndex += 3)
        {
            uint32_t Triangle[3]{};
            for (uint32_t Corner = 0; Corner < 3; ++Corner)
            {
                if (!ReadSourceIndex(
                        SourceIndices, FirstIndex + Corner,
                        bSourceIndices32Bit, Triangle[Corner])
                    || Triangle[Corner] >= SourceVertexCount)
                {
                    return false;
                }
            }

            uint32_t NewUniqueVertices = 0;
            for (uint32_t Corner = 0; Corner < 3; ++Corner)
            {
                if (VertexRemap.find(Triangle[Corner]) != VertexRemap.end())
                    continue;
                bool bDuplicateInTriangle = false;
                for (uint32_t PreviousCorner = 0; PreviousCorner < Corner; ++PreviousCorner)
                    bDuplicateInTriangle = bDuplicateInTriangle
                        || Triangle[PreviousCorner] == Triangle[Corner];
                if (!bDuplicateInTriangle)
                    ++NewUniqueVertices;
            }

            if (!VertexRemap.empty()
                && VertexRemap.size() + NewUniqueVertices > 65536u)
            {
                FinishTile();
            }

            for (uint32_t Corner = 0; Corner < 3; ++Corner)
            {
                const uint32_t SourceVertexIndex = Triangle[Corner];
                auto It = VertexRemap.find(SourceVertexIndex);
                if (It == VertexRemap.end())
                {
                    const uint16_t LocalIndex =
                        static_cast<uint16_t>(VertexRemap.size());
                    VertexRemap.emplace(SourceVertexIndex, LocalIndex);
                    const uint8_t* SourceVertex = SourceVertices.GetData()
                        + static_cast<std::size_t>(SourceVertexIndex) * Stride;
                    TiledVertices.insert(TiledVertices.end(), SourceVertex, SourceVertex + Stride);
                    TiledIndices.push_back(LocalIndex);
                }
                else
                {
                    TiledIndices.push_back(It->second);
                }
            }
        }
        FinishTile();

        const uint64_t TiledVertexBytes = TiledVertices.size();
        const uint64_t TiledIndexBytes = TiledIndices.size() * sizeof(uint16_t);
        if (DrawArguments.empty() || TiledVertexBytes == 0
            || TiledVertexBytes > MaxMeshBufferBytes
            || TiledIndexBytes > MaxMeshBufferBytes
            || TiledVertices.size() / Stride > std::numeric_limits<uint32_t>::max())
        {
            return false;
        }

        OutVertices.SetNum(static_cast<int32_t>(TiledVertexBytes));
        std::memcpy(OutVertices.GetData(), TiledVertices.data(),
            static_cast<std::size_t>(TiledVertexBytes));
        OutIndices.SetNum(static_cast<int32_t>(TiledIndexBytes));
        std::memcpy(OutIndices.GetData(), TiledIndices.data(),
            static_cast<std::size_t>(TiledIndexBytes));
        OutDrawArguments.SetNum(static_cast<int32_t>(DrawArguments.size()));
        std::memcpy(OutDrawArguments.GetData(), DrawArguments.data(),
            DrawArguments.size() * sizeof(FDrawIndexedIndirectArguments));
        OutVertexCount = static_cast<uint32_t>(TiledVertices.size() / Stride);
        return true;
    }

    bool ConvertIndexDataTo16Bit(
        const TArray<uint8_t>& SourceIndices,
        uint32_t IndexCount,
        bool bSourceIndices32Bit,
        TArray<uint8_t>& OutIndices)
    {
        OutIndices.Empty();
        if (!bSourceIndices32Bit)
            return false;

        const uint64_t OutputSize = static_cast<uint64_t>(IndexCount) * sizeof(uint16_t);
        if (OutputSize == 0 || OutputSize > MaxMeshBufferBytes
            || OutputSize > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        {
            return false;
        }

        OutIndices.SetNum(static_cast<int32_t>(OutputSize));
        for (uint32_t Index = 0; Index < IndexCount; ++Index)
        {
            uint32_t Value = 0;
            if (!ReadSourceIndex(SourceIndices, Index, true, Value) || Value > UINT16_MAX)
                return false;
            const uint16_t SmallValue = static_cast<uint16_t>(Value);
            std::memcpy(OutIndices.GetData() + static_cast<std::size_t>(Index) * sizeof(uint16_t),
                &SmallValue, sizeof(SmallValue));
        }
        return true;
    }
    }

    uint16_t FloatToHalf(float Value)
    {
        uint32_t Bits = 0;
        std::memcpy(&Bits, &Value, sizeof(Bits));
        const uint32_t Sign = (Bits >> 16) & 0x8000u;
        const uint32_t Exponent = (Bits >> 23) & 0xFFu;
        uint32_t Mantissa = Bits & 0x7FFFFFu;

        if (Exponent == 0xFFu)
            return static_cast<uint16_t>(Sign | (Mantissa ? 0x7E00u : 0x7C00u));

        const int32_t HalfExponent = static_cast<int32_t>(Exponent) - 127 + 15;
        if (HalfExponent >= 31)
            return static_cast<uint16_t>(Sign | 0x7C00u);

        if (HalfExponent <= 0)
        {
            if (HalfExponent < -10)
                return static_cast<uint16_t>(Sign);

            Mantissa |= 0x800000u;
            const uint32_t Shift = static_cast<uint32_t>(14 - HalfExponent);
            uint32_t HalfMantissa = Mantissa >> Shift;
            const uint32_t Remainder = Mantissa & ((1u << Shift) - 1u);
            const uint32_t Halfway = 1u << (Shift - 1u);
            if (Remainder > Halfway || (Remainder == Halfway && (HalfMantissa & 1u)))
                ++HalfMantissa;
            return static_cast<uint16_t>(Sign | HalfMantissa);
        }

        uint32_t HalfMantissa = Mantissa >> 13;
        const uint32_t Remainder = Mantissa & 0x1FFFu;
        if (Remainder > 0x1000u || (Remainder == 0x1000u && (HalfMantissa & 1u)))
        {
            ++HalfMantissa;
            if (HalfMantissa == 0x400u)
            {
                HalfMantissa = 0;
                if (HalfExponent + 1 >= 31)
                    return static_cast<uint16_t>(Sign | 0x7C00u);
                return static_cast<uint16_t>(
                    Sign | (static_cast<uint32_t>(HalfExponent + 1) << 10));
            }
        }

        return static_cast<uint16_t>(
            Sign | (static_cast<uint32_t>(HalfExponent) << 10) | HalfMantissa);
    }

    float HalfToFloat(uint16_t Half)
    {
        const uint32_t Sign = (static_cast<uint32_t>(Half & 0x8000u)) << 16;
        uint32_t Exponent = (Half >> 10) & 0x1Fu;
        uint32_t Mantissa = Half & 0x3FFu;
        uint32_t Bits = 0;

        if (Exponent == 0)
        {
            if (Mantissa == 0)
                Bits = Sign;
            else
            {
                int32_t E = -14;
                while ((Mantissa & 0x400u) == 0)
                {
                    Mantissa <<= 1;
                    --E;
                }
                Mantissa &= 0x3FFu;
                Bits = Sign
                    | (static_cast<uint32_t>(E + 127) << 23)
                    | (Mantissa << 13);
            }
        }
        else if (Exponent == 0x1Fu)
        {
            Bits = Sign | 0x7F800000u | (Mantissa << 13);
        }
        else
        {
            Bits = Sign
                | ((Exponent - 15u + 127u) << 23)
                | (Mantissa << 13);
        }

        float Result = 0.0f;
        std::memcpy(&Result, &Bits, sizeof(Result));
        return Result;
    }

    uint32_t GetVertexFormatComponentCount(ERenderVertexFormat Format)
    {
        switch (Format)
        {
        case ERenderVertexFormat::Float1: return 1;
        case ERenderVertexFormat::Float2:
        case ERenderVertexFormat::Float16x2:
        case ERenderVertexFormat::UNorm16x2:
        case ERenderVertexFormat::Int16x2:
        case ERenderVertexFormat::SNorm16x2: return 2;
        case ERenderVertexFormat::Float3:
        case ERenderVertexFormat::Float16x3: return 3;
        case ERenderVertexFormat::Float4:
        case ERenderVertexFormat::Float16x4:
        case ERenderVertexFormat::UInt8x4:
        case ERenderVertexFormat::UNorm8x4:
        case ERenderVertexFormat::Int16x4:
        case ERenderVertexFormat::SNorm16x4:
        case ERenderVertexFormat::UNorm16x4:
        case ERenderVertexFormat::SNorm8x4: return 4;
        default: return 0;
        }
    }

    bool IsFloatFormat(ERenderVertexFormat Format)
    {
        return Format == ERenderVertexFormat::Float1
            || Format == ERenderVertexFormat::Float2
            || Format == ERenderVertexFormat::Float3
            || Format == ERenderVertexFormat::Float4;
    }

    bool TryChooseCompressedFormat(
        ERenderVertexElement Element,
        ERenderVertexFormat SourceFormat,
        const uint8_t* SourceVertices,
        uint32_t VertexCount,
        uint16_t SourceStride,
        uint16_t SourceOffset,
        ERenderVertexFormat& OutFormat)
    {
        OutFormat = SourceFormat;
        if (!IsFloatFormat(SourceFormat))
            return false;

        const uint32_t Components = GetVertexFormatComponentCount(SourceFormat);
        const uint32_t ComponentBytes = sizeof(float);
        const bool bDirectionAttribute =
            Element == ERenderVertexElement::Normal
            || Element == ERenderVertexElement::Tangent
            || Element == ERenderVertexElement::Binormal;

        if ((SourceFormat == ERenderVertexFormat::Float3
                || SourceFormat == ERenderVertexFormat::Float4)
            && bDirectionAttribute)
        {
            for (uint32_t Vertex = 0; Vertex < VertexCount; ++Vertex)
            {
                const uint8_t* Attribute = SourceVertices
                    + static_cast<uint64_t>(Vertex) * SourceStride + SourceOffset;
                for (uint32_t Component = 0; Component < Components; ++Component)
                {
                    float Value = 0.0f;
                    std::memcpy(&Value, Attribute + Component * ComponentBytes, sizeof(Value));
                    if (!std::isfinite(Value) || Value < -1.001f || Value > 1.001f)
                        return false;
                }
            }
            OutFormat = ERenderVertexFormat::SNorm8x4;
            return true;
        }

        if (SourceFormat == ERenderVertexFormat::Float4
            && (Element == ERenderVertexElement::Color
                || Element == ERenderVertexElement::BlendWeights))
        {
            for (uint32_t Vertex = 0; Vertex < VertexCount; ++Vertex)
            {
                const uint8_t* Attribute = SourceVertices
                    + static_cast<uint64_t>(Vertex) * SourceStride + SourceOffset;
                for (uint32_t Component = 0; Component < 4; ++Component)
                {
                    float Value = 0.0f;
                    std::memcpy(&Value, Attribute + Component * ComponentBytes, sizeof(Value));
                    if (!std::isfinite(Value) || Value < 0.0f || Value > 1.0f)
                        return false;
                }
            }
            OutFormat = ERenderVertexFormat::UNorm8x4;
            return true;
        }

        if (SourceFormat != ERenderVertexFormat::Float2
            && SourceFormat != ERenderVertexFormat::Float3
            && SourceFormat != ERenderVertexFormat::Float4)
        {
            return false;
        }

        // Only compress UVs and geometric vectors. Arbitrary Float4 payloads
        // may contain colors, weights or application data with wider ranges.
        if (SourceFormat == ERenderVertexFormat::Float2
            && Element != ERenderVertexElement::TexCoord)
            return false;
        if (SourceFormat == ERenderVertexFormat::Float3 && !bDirectionAttribute
            && Element != ERenderVertexElement::Position)
            return false;

        for (uint32_t Vertex = 0; Vertex < VertexCount; ++Vertex)
        {
            const uint8_t* Attribute = SourceVertices
                + static_cast<uint64_t>(Vertex) * SourceStride + SourceOffset;
            for (uint32_t Component = 0; Component < Components; ++Component)
            {
                float Value = 0.0f;
                std::memcpy(&Value, Attribute + Component * ComponentBytes, sizeof(Value));
                if (!std::isfinite(Value) || std::fabs(Value) > 65504.0f)
                    return false;

                const float Reconstructed = HalfToFloat(FloatToHalf(Value));
                const float AllowedError = std::max(1.0e-4f, std::fabs(Value) * 5.0e-4f);
                if (!std::isfinite(Reconstructed)
                    || std::fabs(Reconstructed - Value) > AllowedError)
                {
                    return false;
                }
            }
        }

        OutFormat = SourceFormat == ERenderVertexFormat::Float2
            ? ERenderVertexFormat::Float16x2
            : (SourceFormat == ERenderVertexFormat::Float3
                ? ERenderVertexFormat::Float16x3
                : ERenderVertexFormat::Float16x4);
        return true;
    }

    bool BuildCompressedVertexStream(
        const FRenderVertexLayout& SourceLayout,
        const uint8_t* SourceVertices,
        uint32_t VertexCount,
        FRenderVertexLayout& OutLayout,
        std::vector<uint8_t>& OutVertices)
    {
        if (!SourceVertices || VertexCount == 0 || !IsValidVertexLayout(SourceLayout))
            return false;

        OutLayout = SourceLayout;
        uint32_t NewStride = 0;
        for (uint8_t Index = 0; Index < SourceLayout.AttributeCount; ++Index)
        {
            FRenderVertexAttribute& Attribute = OutLayout.Attributes[Index];
            ERenderVertexFormat CompressedFormat = Attribute.Format;
            TryChooseCompressedFormat(
                Attribute.Element, Attribute.Format, SourceVertices, VertexCount,
                SourceLayout.Stride, Attribute.Offset, CompressedFormat);
            Attribute.Format = CompressedFormat;
            const uint32_t AttributeSize = GetVertexFormatSize(CompressedFormat);
            const uint32_t Alignment = IsFloatFormat(CompressedFormat) ? 4u
                : ((CompressedFormat == ERenderVertexFormat::Float16x2
                    || CompressedFormat == ERenderVertexFormat::Float16x3
                    || CompressedFormat == ERenderVertexFormat::Float16x4
                    || CompressedFormat == ERenderVertexFormat::UNorm16x2
                    || CompressedFormat == ERenderVertexFormat::UNorm16x4
                    || CompressedFormat == ERenderVertexFormat::Int16x2
                    || CompressedFormat == ERenderVertexFormat::Int16x4
                    || CompressedFormat == ERenderVertexFormat::SNorm16x2
                    || CompressedFormat == ERenderVertexFormat::SNorm16x4) ? 2u : 1u);
            NewStride = (NewStride + Alignment - 1u) & ~(Alignment - 1u);
            if (AttributeSize == 0 || NewStride + AttributeSize > UINT16_MAX)
                return false;
            Attribute.Offset = static_cast<uint16_t>(NewStride);
            NewStride += AttributeSize;
        }

        if (NewStride == 0
            || static_cast<uint64_t>(NewStride) * VertexCount > MaxMeshBufferBytes)
        {
            return false;
        }
        OutLayout.Stride = static_cast<uint16_t>(NewStride);
        OutVertices.resize(static_cast<size_t>(NewStride) * VertexCount);

        for (uint8_t Index = 0; Index < SourceLayout.AttributeCount; ++Index)
        {
            const FRenderVertexAttribute& SourceAttribute = SourceLayout.Attributes[Index];
            const FRenderVertexAttribute& DestinationAttribute = OutLayout.Attributes[Index];
            const uint32_t Components = GetVertexFormatComponentCount(SourceAttribute.Format);
            const uint32_t SourceSize = GetVertexFormatSize(SourceAttribute.Format);
            const uint32_t DestinationSize = GetVertexFormatSize(DestinationAttribute.Format);
            for (uint32_t Vertex = 0; Vertex < VertexCount; ++Vertex)
            {
                const uint8_t* Source = SourceVertices
                    + static_cast<uint64_t>(Vertex) * SourceLayout.Stride
                    + SourceAttribute.Offset;
                uint8_t* Destination = OutVertices.data()
                    + static_cast<uint64_t>(Vertex) * NewStride
                    + DestinationAttribute.Offset;

                if (IsFloatFormat(SourceAttribute.Format)
                    && (DestinationAttribute.Format == ERenderVertexFormat::Float16x2
                        || DestinationAttribute.Format == ERenderVertexFormat::Float16x3
                        || DestinationAttribute.Format == ERenderVertexFormat::Float16x4))
                {
                    for (uint32_t Component = 0; Component < Components; ++Component)
                    {
                        float Value = 0.0f;
                        std::memcpy(&Value, Source + Component * sizeof(float), sizeof(Value));
                        const uint16_t Half = FloatToHalf(Value);
                        std::memcpy(Destination + Component * sizeof(uint16_t), &Half, sizeof(Half));
                    }
                    if (DestinationAttribute.Format == ERenderVertexFormat::Float16x3)
                    {
                        const uint16_t Padding = FloatToHalf(1.0f);
                        std::memcpy(Destination + 3 * sizeof(uint16_t), &Padding, sizeof(Padding));
                    }
                }
                else if (DestinationAttribute.Format == ERenderVertexFormat::SNorm8x4)
                {
                    const uint32_t SourceComponents =
                        GetVertexFormatComponentCount(SourceAttribute.Format);
                    for (uint32_t Component = 0; Component < 4; ++Component)
                    {
                        float Value = 1.0f;
                        if (Component < SourceComponents)
                            std::memcpy(&Value, Source + Component * sizeof(float), sizeof(Value));
                        const int32_t Quantized = static_cast<int32_t>(
                            std::lrint(std::max(-1.0f, std::min(1.0f, Value)) * 127.0f));
                        const int8_t Packed = static_cast<int8_t>(Quantized);
                        std::memcpy(Destination + Component, &Packed, sizeof(Packed));
                    }
                }
                else if (DestinationAttribute.Format == ERenderVertexFormat::UNorm8x4)
                {
                    for (uint32_t Component = 0; Component < 4; ++Component)
                    {
                        float Value = 0.0f;
                        std::memcpy(&Value, Source + Component * sizeof(float), sizeof(Value));
                        const uint32_t Quantized = static_cast<uint32_t>(
                            std::lrint(std::max(0.0f, std::min(1.0f, Value)) * 255.0f));
                        const uint8_t Packed = static_cast<uint8_t>(Quantized);
                        std::memcpy(Destination + Component, &Packed, sizeof(Packed));
                    }
                }
                else
                {
                    std::memcpy(Destination, Source, std::min(SourceSize, DestinationSize));
                }
            }
        }
        return true;
    }

    struct FStaticMeshIndexedIndirectArguments
    {
        uint32_t IndexCountPerInstance = 0;
        uint32_t InstanceCount = 1;
        uint32_t StartIndexLocation = 0;
        int32_t BaseVertexLocation = 0;
        uint32_t StartInstanceLocation = 0;
    };
    static_assert(sizeof(FStaticMeshIndexedIndirectArguments) == 20);

    struct FStaticMeshTileBounds
    {
        float CenterRadius[4] = { 0.0f, 0.0f, 0.0f, -1.0f };
    };
    static_assert(sizeof(FStaticMeshTileBounds) == 16);

    bool ReadRuntimeVertexPosition(
        const uint8_t* Vertex,
        const FRenderVertexLayout& Layout,
        float OutPosition[3])
    {
        const FRenderVertexAttribute* PositionAttribute = nullptr;
        for (uint8_t Index = 0; Index < Layout.AttributeCount; ++Index)
            if (Layout.Attributes[Index].Element == ERenderVertexElement::Position)
            {
                PositionAttribute = &Layout.Attributes[Index];
                break;
            }
        if (!PositionAttribute)
            return false;

        const uint8_t* Source = Vertex + PositionAttribute->Offset;
        switch (PositionAttribute->Format)
        {
        case ERenderVertexFormat::Float3:
        case ERenderVertexFormat::Float4:
            std::memcpy(OutPosition, Source, sizeof(float) * 3);
            break;
        case ERenderVertexFormat::Float16x3:
        case ERenderVertexFormat::Float16x4:
            for (uint32_t Component = 0; Component < 3; ++Component)
            {
                uint16_t Half = 0;
                std::memcpy(&Half, Source + Component * sizeof(uint16_t), sizeof(Half));
                OutPosition[Component] = HalfToFloat(Half);
            }
            break;
        default:
            return false;
        }

        return std::isfinite(OutPosition[0])
            && std::isfinite(OutPosition[1])
            && std::isfinite(OutPosition[2]);
    }

    bool BuildTiled16BitGeometry(
        const std::vector<uint8_t>& SourceVertices,
        uint32_t SourceVertexCount,
        const FRenderVertexLayout& VertexLayout,
        const uint8_t* SourceIndices,
        uint32_t IndexCount,
        std::vector<uint8_t>& OutVertices,
        std::vector<uint16_t>& OutIndices,
        std::vector<FStaticMeshIndexedIndirectArguments>& OutArguments,
        std::vector<FStaticMeshTileBounds>& OutBounds)
    {
        const uint32_t VertexStride = VertexLayout.Stride;
        if (!SourceIndices || IndexCount == 0 || (IndexCount % 3) != 0
            || VertexStride == 0 || SourceVertices.size()
                != static_cast<uint64_t>(SourceVertexCount) * VertexStride)
        {
            return false;
        }

        std::unordered_map<uint32_t, uint16_t> Remap;
        Remap.reserve(65536);
        uint32_t TileFirstIndex = 0;
        uint32_t TileBaseVertex = 0;
        float TileMinimum[3] = {
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max()};
        float TileMaximum[3] = {
            -std::numeric_limits<float>::max(),
            -std::numeric_limits<float>::max(),
            -std::numeric_limits<float>::max()};
        bool bHasTileBounds = false;

        const auto FlushTile = [&]()
        {
            const uint32_t TileIndexCount =
                static_cast<uint32_t>(OutIndices.size()) - TileFirstIndex;
            if (TileIndexCount == 0)
                return;
            FStaticMeshIndexedIndirectArguments Arguments;
            Arguments.IndexCountPerInstance = TileIndexCount;
            Arguments.InstanceCount = 1;
            Arguments.StartIndexLocation = TileFirstIndex;
            Arguments.BaseVertexLocation = static_cast<int32_t>(TileBaseVertex);
            OutArguments.push_back(Arguments);

            FStaticMeshTileBounds Bounds;
            if (bHasTileBounds)
            {
                float RadiusSquared = 0.0f;
                for (uint32_t Axis = 0; Axis < 3; ++Axis)
                {
                    const float Center = (TileMinimum[Axis] + TileMaximum[Axis]) * 0.5f;
                    const float Extent = (TileMaximum[Axis] - TileMinimum[Axis]) * 0.5f;
                    Bounds.CenterRadius[Axis] = Center;
                    RadiusSquared += Extent * Extent;
                }
                Bounds.CenterRadius[3] = std::sqrt(RadiusSquared);
            }
            OutBounds.push_back(Bounds);

            TileFirstIndex = static_cast<uint32_t>(OutIndices.size());
            TileBaseVertex = static_cast<uint32_t>(OutVertices.size() / VertexStride);
            Remap.clear();
            for (uint32_t Axis = 0; Axis < 3; ++Axis)
            {
                TileMinimum[Axis] = std::numeric_limits<float>::max();
                TileMaximum[Axis] = -std::numeric_limits<float>::max();
            }
            bHasTileBounds = false;
        };

        for (uint32_t FirstIndex = 0; FirstIndex < IndexCount; FirstIndex += 3)
        {
            uint32_t Triangle[3]{};
            std::memcpy(Triangle,
                SourceIndices + static_cast<uint64_t>(FirstIndex) * sizeof(uint32_t),
                sizeof(Triangle));

            uint32_t NewUniqueVertices = 0;
            for (uint32_t Corner = 0; Corner < 3; ++Corner)
            {
                if (Remap.find(Triangle[Corner]) != Remap.end())
                    continue;
                bool bDuplicateInTriangle = false;
                for (uint32_t Previous = 0; Previous < Corner; ++Previous)
                    if (Triangle[Previous] == Triangle[Corner])
                    {
                        bDuplicateInTriangle = true;
                        break;
                    }
                if (!bDuplicateInTriangle)
                    ++NewUniqueVertices;
            }

            if (!Remap.empty() && Remap.size() + NewUniqueVertices > 65536u)
                FlushTile();

            for (uint32_t Corner = 0; Corner < 3; ++Corner)
            {
                const uint32_t GlobalIndex = Triangle[Corner];
                auto It = Remap.find(GlobalIndex);
                if (It == Remap.end())
                {
                    if (GlobalIndex >= SourceVertexCount || Remap.size() >= 65536u)
                        return false;
                    const uint16_t LocalIndex = static_cast<uint16_t>(Remap.size());
                    It = Remap.emplace(GlobalIndex, LocalIndex).first;
                    const uint8_t* Vertex = SourceVertices.data()
                        + static_cast<uint64_t>(GlobalIndex) * VertexStride;
                    OutVertices.insert(OutVertices.end(), Vertex, Vertex + VertexStride);
                    float Position[3]{};
                    if (ReadRuntimeVertexPosition(Vertex, VertexLayout, Position))
                    {
                        bHasTileBounds = true;
                        for (uint32_t Axis = 0; Axis < 3; ++Axis)
                        {
                            TileMinimum[Axis] = std::min(TileMinimum[Axis], Position[Axis]);
                            TileMaximum[Axis] = std::max(TileMaximum[Axis], Position[Axis]);
                        }
                    }
                }
                OutIndices.push_back(It->second);
            }
        }

        FlushTile();
        return !OutArguments.empty()
            && OutBounds.size() == OutArguments.size()
            && OutVertices.size() <= MaxMeshBufferBytes
            && OutIndices.size() * sizeof(uint16_t) <= MaxMeshBufferBytes;
    }

    bool Convert32BitIndicesTo16Bit(
        const uint8_t* SourceIndices,
        uint32_t IndexCount,
        std::vector<uint16_t>& OutIndices)
    {
        if (!SourceIndices || IndexCount == 0)
            return false;
        OutIndices.resize(IndexCount);
        for (uint32_t Index = 0; Index < IndexCount; ++Index)
        {
            uint32_t Value = 0;
            std::memcpy(&Value,
                SourceIndices + static_cast<uint64_t>(Index) * sizeof(uint32_t),
                sizeof(Value));
            if (Value > UINT16_MAX)
                return false;
            OutIndices[Index] = static_cast<uint16_t>(Value);
        }
        return true;
    }
}

RStaticMesh::~RStaticMesh()
{
    ReleaseResources();
}

bool RStaticMesh::SetVertexData(
    const FRenderVertexLayout& Layout,
    const void* Vertices,
    uint32_t InVertexCount,
    const char* DebugName)
{
    FThreadContext::CheckGameThread("RStaticMesh::SetVertexData");
    if (!IsValidVertexLayout(Layout) || !Vertices || InVertexCount == 0)
        return false;

    const uint64_t Size = static_cast<uint64_t>(Layout.Stride) * InVertexCount;
    if (Size == 0 || Size > MaxMeshBufferBytes
        || Size > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        return false;

    if (IndexCount > 0
        && !ValidateIndexData(IndexData, IndexCount, b32BitIndices, InVertexCount))
        return false;

    TArray<uint8_t> NewData;
    NewData.SetNum(static_cast<int32_t>(Size));
    std::memcpy(NewData.GetData(), Vertices, static_cast<std::size_t>(Size));

    ReleaseResources();
    VertexLayout = Layout;
    VertexCount = InVertexCount;
    VertexData = eastl::move(NewData);
    VertexDebugName = DebugName ? FString(DebugName) : FString();
    return true;
}

bool RStaticMesh::SetIndexData(
    const void* Indices,
    uint32_t InIndexCount,
    bool bIn32BitIndices,
    const char* DebugName)
{
    FThreadContext::CheckGameThread("RStaticMesh::SetIndexData");
    if (!Indices || InIndexCount == 0 || VertexCount == 0)
        return false;

    const uint32_t IndexStride = bIn32BitIndices
        ? static_cast<uint32_t>(sizeof(uint32_t))
        : static_cast<uint32_t>(sizeof(uint16_t));
    const uint64_t Size = static_cast<uint64_t>(IndexStride) * InIndexCount;
    if (Size == 0 || Size > MaxMeshBufferBytes
        || Size > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        return false;

    TArray<uint8_t> NewData;
    NewData.SetNum(static_cast<int32_t>(Size));
    std::memcpy(NewData.GetData(), Indices, static_cast<std::size_t>(Size));
    if (!ValidateIndexData(NewData, InIndexCount, bIn32BitIndices, VertexCount))
        return false;

    ReleaseResources();
    IndexData = eastl::move(NewData);
    IndexCount = InIndexCount;
    b32BitIndices = bIn32BitIndices;
    IndexDebugName = DebugName ? FString(DebugName) : FString();
    return true;
}

void RStaticMesh::SetTileVisibilityProgram(
    const TSharedPtr<FShaderProgram>& Program)
{
    FThreadContext::CheckGameThread("RStaticMesh::SetTileVisibilityProgram");
    if (Program.IsValid() && (!Program->IsValid() || !Program->IsCompute()))
    {
        TELOS_LOG(LogCore, Warning,
            "[StaticMesh] Ignoring a non-compute tile visibility program for '{}'.",
            GetAssetPath().CStr());
        return;
    }
    TileVisibilityProgram = Program;
}

void RStaticMesh::ClearIndexData()
{
    FThreadContext::CheckGameThread("RStaticMesh::ClearIndexData");
    IndexBuffer.Reset();
    IndirectArguments.Reset();
    TileBounds.Reset();
    TileCommandSource.Reset();
    IndirectDrawCount = 0;
    IndexData.Empty();
    IndexCount = 0;
    IndexDebugName.Empty();
}

bool RStaticMesh::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexLayout& Layout,
    const void* Vertices,
    uint32_t InVertexCount,
    const char* DebugName)
{
    return SetVertexData(Layout, Vertices, InVertexCount, DebugName)
        && InitializeResources(Device);
}

bool RStaticMesh::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexBufferDesc& Desc,
    const void* InitialData,
    uint32_t InVertexCount)
{
    if (!Desc.IsValid() || !InitialData
        || static_cast<uint64_t>(Desc.Layout.Stride) * InVertexCount != Desc.Size)
        return false;

    return SetVertexData(
            Desc.Layout, InitialData, InVertexCount, Desc.DebugName.CStr())
        && InitializeResources(Device);
}

bool RStaticMesh::CreateIndexBuffer(
    FRenderDevice& Device,
    const void* Indices,
    uint32_t InIndexCount,
    bool bIn32BitIndices,
    const char* DebugName)
{
    return SetIndexData(Indices, InIndexCount, bIn32BitIndices, DebugName)
        && InitializeResources(Device);
}

bool RStaticMesh::CreateIndexBuffer(
    FRenderDevice& Device,
    const FRenderIndexBufferDesc& Desc,
    const void* InitialData,
    uint32_t InIndexCount)
{
    const uint32_t IndexStride = Desc.b32BitIndices
        ? static_cast<uint32_t>(sizeof(uint32_t))
        : static_cast<uint32_t>(sizeof(uint16_t));
    if (!Desc.IsValid() || !InitialData
        || static_cast<uint64_t>(IndexStride) * InIndexCount != Desc.Size)
        return false;

    return SetIndexData(
            InitialData, InIndexCount, Desc.b32BitIndices, Desc.DebugName.CStr())
        && InitializeResources(Device);
}

bool RStaticMesh::InitializeResources(FRenderDevice& Device)
{
    FThreadContext::CheckGameThread("RStaticMesh::InitializeResources");
    if (!ValidateSourceGeometry())
        return false;

    if (HasVertexBuffer() && (IndexCount == 0 || HasIndexBuffer())
        && (IndirectDrawCount == 0 || (IndirectArguments.IsValid() && IndirectArguments->IsValid())))
    {
        return true;
    }

    // Keep the serialized source buffers untouched. Every device receives a
    // compact runtime stream that can be rebuilt after resource loss.
    FRenderVertexLayout RuntimeLayout;
    std::vector<uint8_t> RuntimeVertices;
    if (!BuildCompressedVertexStream(
            VertexLayout, VertexData.GetData(), VertexCount, RuntimeLayout, RuntimeVertices))
    {
        TELOS_LOG(LogCore, Warning,
            "[StaticMesh] Could not build a valid runtime vertex stream for '{}'.",
            GetAssetPath().CStr());
        return false;
    }

    bool bRuntime32BitIndices = b32BitIndices;
    std::vector<uint8_t> RuntimeIndices;
    std::vector<FStaticMeshIndexedIndirectArguments> TileDrawArguments;
    std::vector<FStaticMeshTileBounds> TileBoundsData;
    uint32_t NewRuntimeVertexCount = VertexCount;

    if (IndexCount != 0)
    {
        if (!b32BitIndices)
        {
            RuntimeIndices.assign(IndexData.GetData(), IndexData.GetData() + IndexData.Num());
            bRuntime32BitIndices = false;
        }
        else
        {
            uint32_t MaximumIndex = 0;
            for (uint32_t Index = 0; Index < IndexCount; ++Index)
            {
                uint32_t Value = 0;
                std::memcpy(&Value,
                    IndexData.GetData() + static_cast<uint64_t>(Index) * sizeof(uint32_t),
                    sizeof(Value));
                MaximumIndex = std::max(MaximumIndex, Value);
            }

            std::vector<uint16_t> CompactIndices;
            if (MaximumIndex <= UINT16_MAX
                && Convert32BitIndicesTo16Bit(IndexData.GetData(), IndexCount, CompactIndices))
            {
                RuntimeIndices.resize(CompactIndices.size() * sizeof(uint16_t));
                std::memcpy(RuntimeIndices.data(), CompactIndices.data(), RuntimeIndices.size());
                bRuntime32BitIndices = false;
            }
            else if (IndexCount % 3 == 0)
            {
                std::vector<uint8_t> TiledVertices;
                std::vector<uint16_t> TiledIndices;
                if (!BuildTiled16BitGeometry(
                        RuntimeVertices,
                        VertexCount,
                        RuntimeLayout,
                        IndexData.GetData(),
                        IndexCount,
                        TiledVertices,
                        TiledIndices,
                        TileDrawArguments,
                        TileBoundsData))
                {
                    TELOS_LOG(LogCore, Warning,
                        "[StaticMesh] Could not tile indexed mesh '{}' into 16-bit ranges.",
                        GetAssetPath().CStr());
                    return false;
                }

                if (TiledVertices.size() / RuntimeLayout.Stride > INT32_MAX)
                    return false;
                NewRuntimeVertexCount = static_cast<uint32_t>(
                    TiledVertices.size() / RuntimeLayout.Stride);
                RuntimeVertices.swap(TiledVertices);

                RuntimeIndices.resize(TiledIndices.size() * sizeof(uint16_t));
                std::memcpy(RuntimeIndices.data(), TiledIndices.data(), RuntimeIndices.size());
                bRuntime32BitIndices = false;
            }
            else
            {
                // Non-triangle topologies cannot be partitioned safely without
                // knowing primitive restart and strip/fan boundaries.
                RuntimeIndices.assign(IndexData.GetData(), IndexData.GetData() + IndexData.Num());
            }
        }

        if (RuntimeIndices.empty() || RuntimeIndices.size() > MaxMeshBufferBytes)
            return false;
    }

    if (RuntimeVertices.empty() || RuntimeVertices.size() > MaxMeshBufferBytes
        || NewRuntimeVertexCount == 0)
    {
        return false;
    }

    FRenderVertexBufferDesc VertexDesc;
    VertexDesc.Size = static_cast<uint32_t>(RuntimeVertices.size());
    VertexDesc.Layout = RuntimeLayout;
    VertexDesc.DebugName = VertexDebugName.IsEmpty()
        ? GetAssetPath() : VertexDebugName;

    TSharedPtr<FVertexBuffer> NewVertexBuffer = MakeShared<FVertexBuffer>();
    if (!NewVertexBuffer->Create(Device, VertexDesc, RuntimeVertices.data()))
        return false;

    TSharedPtr<FIndexBuffer> NewIndexBuffer;
    if (IndexCount > 0)
    {
        FRenderIndexBufferDesc IndexDesc;
        IndexDesc.Size = static_cast<uint32_t>(RuntimeIndices.size());
        IndexDesc.b32BitIndices = bRuntime32BitIndices;
        IndexDesc.DebugName = IndexDebugName.IsEmpty()
            ? GetAssetPath() : IndexDebugName;

        NewIndexBuffer = MakeShared<FIndexBuffer>();
        if (!NewIndexBuffer->Create(Device, IndexDesc, RuntimeIndices.data()))
            return false;
    }

    TSharedPtr<FStorageBuffer> NewIndirectArguments;
    if (!TileDrawArguments.empty())
    {
        const uint64_t ArgumentBytes =
            static_cast<uint64_t>(TileDrawArguments.size())
            * sizeof(FStaticMeshIndexedIndirectArguments);
        if (ArgumentBytes > std::numeric_limits<uint32_t>::max())
            return false;

        FRHIStorageBufferDesc ArgumentDesc;
        ArgumentDesc.Size = ArgumentBytes;
        ArgumentDesc.bIndirectArguments = true;
        ArgumentDesc.DebugName = "StaticMesh16BitTileIndirectArguments";
        NewIndirectArguments = MakeShared<FStorageBuffer>();
        if (!NewIndirectArguments->Create(Device, ArgumentDesc, TileDrawArguments.data()))
            return false;
    }

    TSharedPtr<FStorageBuffer> NewTileBounds;
    if (!TileBoundsData.empty())
    {
        const uint64_t BoundsBytes =
            static_cast<uint64_t>(TileBoundsData.size()) * sizeof(FStaticMeshTileBounds);
        if (BoundsBytes > std::numeric_limits<uint32_t>::max())
            return false;

        FRHIStorageBufferDesc BoundsDesc;
        BoundsDesc.Size = BoundsBytes;
        BoundsDesc.Access = ERHIAccess::Read;
        BoundsDesc.DebugName = "StaticMesh16BitTileBounds";
        NewTileBounds = MakeShared<FStorageBuffer>();
        if (!NewTileBounds->Create(Device, BoundsDesc, TileBoundsData.data()))
            return false;
    }

    TSharedPtr<FStorageBuffer> NewTileCommandSource;
    if (!TileDrawArguments.empty())
    {
        const uint64_t SourceBytes =
            static_cast<uint64_t>(TileDrawArguments.size())
            * sizeof(FStaticMeshIndexedIndirectArguments);
        FRHIStorageBufferDesc SourceDesc;
        SourceDesc.Size = SourceBytes;
        SourceDesc.Access = ERHIAccess::Read;
        SourceDesc.DebugName = "StaticMesh16BitTileSourceCommands";
        NewTileCommandSource = MakeShared<FStorageBuffer>();
        if (!NewTileCommandSource->Create(Device, SourceDesc, TileDrawArguments.data()))
            return false;
    }

    VertexBuffer = eastl::move(NewVertexBuffer);
    IndexBuffer = eastl::move(NewIndexBuffer);
    IndirectArguments = eastl::move(NewIndirectArguments);
    TileBounds = eastl::move(NewTileBounds);
    TileCommandSource = eastl::move(NewTileCommandSource);
    IndirectDrawCount = static_cast<uint32_t>(TileDrawArguments.size());
    this->RuntimeVertexCount = NewRuntimeVertexCount;

    const uint64_t RuntimeGpuBytes =
        static_cast<uint64_t>(VertexDesc.Size)
        + (IndexBuffer.IsValid() ? IndexBuffer->GetDesc().Size : 0u)
        + (IndirectArguments.IsValid() ? IndirectArguments->GetDesc().Size : 0u)
        + (TileBounds.IsValid() ? TileBounds->GetDesc().Size : 0u)
        + (TileCommandSource.IsValid() ? TileCommandSource->GetDesc().Size : 0u);
    TELOS_LOG(LogCore, Info,
        "[StaticMesh] Runtime geometry '{}': vertices {} -> {} (stride {} -> {}), "
        "indices {} ({}-bit), tile draws {}, GPU bytes {}.",
        GetAssetPath().CStr(),
        VertexCount,
        RuntimeVertexCount,
        VertexLayout.Stride,
        RuntimeLayout.Stride,
        IndexCount,
        bRuntime32BitIndices ? 32 : 16,
        IndirectDrawCount,
        RuntimeGpuBytes);
    return true;
}

void RStaticMesh::ReleaseResources()
{
    FThreadContext::CheckGameThread("RStaticMesh::ReleaseResources");
    VertexBuffer.Reset();
    IndexBuffer.Reset();
    IndirectArguments.Reset();
    TileBounds.Reset();
    TileCommandSource.Reset();
    IndirectDrawCount = 0;
    RuntimeVertexCount = 0;
}

bool RStaticMesh::HasSourceGeometry() const
{
    return ValidateSourceGeometry();
}

bool RStaticMesh::ValidateSourceGeometry() const
{
    if (!IsValidVertexLayout(VertexLayout) || VertexCount == 0
        || VertexData.IsEmpty())
        return false;

    const uint64_t VertexBytes =
        static_cast<uint64_t>(VertexLayout.Stride) * VertexCount;
    if (VertexBytes != static_cast<uint64_t>(VertexData.Num())
        || VertexBytes > MaxMeshBufferBytes)
        return false;

    return ValidateIndexData(IndexData, IndexCount, b32BitIndices, VertexCount);
}

bool RStaticMesh::IsValid() const
{
    return HasVertexBuffer() && VertexCount > 0
        && (IndexCount == 0 || HasIndexBuffer());
}

void RStaticMesh::SetBounds(const FVector3f& Center, float Radius)
{
    FThreadContext::CheckGameThread("RStaticMesh::SetBounds");
    bHasBounds = std::isfinite(Center.X) && std::isfinite(Center.Y)
        && std::isfinite(Center.Z) && std::isfinite(Radius) && Radius >= 0.0f;
    BoundsCenter = bHasBounds ? Center : FVector3f::ZeroVector;
    BoundsRadius = bHasBounds ? Radius : 0.0f;
}

void RStaticMesh::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.IsError())
        return;

    if (Ar.IsSaving()
        && (!ValidateSourceGeometry()
            || VertexCount > Ar.GetMaxContainerElements()
            || IndexCount > Ar.GetMaxContainerElements()))
    {
        Ar.SetError();
        return;
    }

    Ar << VertexLayout.Stride;
    Ar << VertexLayout.AttributeCount;
    if (Ar.IsLoading())
    {
        ReleaseResources();
        VertexData.Empty();
        IndexData.Empty();
        VertexDebugName.Empty();
        IndexDebugName.Empty();
        if (VertexLayout.AttributeCount > FRenderVertexLayout::MaxAttributes)
        {
            Ar.SetError();
            return;
        }
    }

    for (uint8_t Index = 0;
         Index < VertexLayout.AttributeCount && !Ar.IsError(); ++Index)
    {
        FRenderVertexAttribute& Attribute = VertexLayout.Attributes[Index];
        Ar << Attribute.Element;
        Ar << Attribute.Format;
        Ar << Attribute.Offset;
    }

    Ar << VertexCount;
    uint32_t VertexByteCount = Ar.IsSaving()
        ? static_cast<uint32_t>(VertexData.Num()) : 0;
    Ar << VertexByteCount;
    if (Ar.IsError())
        return;

    if (Ar.IsLoading())
    {
        const uint64_t ExpectedSize =
            static_cast<uint64_t>(VertexLayout.Stride) * VertexCount;
        if (VertexCount == 0
            || VertexCount > Ar.GetMaxContainerElements()
            || ExpectedSize == 0 || ExpectedSize != VertexByteCount
            || VertexByteCount > MaxMeshBufferBytes
            || VertexByteCount > static_cast<uint32_t>(TArray<uint8_t>::MaxSize))
        {
            Ar.SetError();
            return;
        }
        VertexData.SetNum(static_cast<int32_t>(VertexByteCount));
    }
    else if (VertexByteCount != static_cast<uint32_t>(VertexData.Num()))
    {
        Ar.SetError();
        return;
    }
    if (VertexByteCount > 0)
        Ar.SerializeBytes(VertexData.GetData(), VertexByteCount);

    Ar << IndexCount;
    Ar << b32BitIndices;
    uint32_t IndexByteCount = Ar.IsSaving()
        ? static_cast<uint32_t>(IndexData.Num()) : 0;
    Ar << IndexByteCount;
    if (Ar.IsError())
        return;

    if (Ar.IsLoading())
    {
        const uint64_t ExpectedSize =
            static_cast<uint64_t>(IndexCount)
            * (b32BitIndices ? sizeof(uint32_t) : sizeof(uint16_t));
        if (IndexCount > Ar.GetMaxContainerElements()
            || ExpectedSize != IndexByteCount
            || IndexByteCount > MaxMeshBufferBytes
            || IndexByteCount > static_cast<uint32_t>(TArray<uint8_t>::MaxSize))
        {
            Ar.SetError();
            return;
        }
        if (IndexByteCount > 0)
            IndexData.SetNum(static_cast<int32_t>(IndexByteCount));
    }
    else if (IndexByteCount != static_cast<uint32_t>(IndexData.Num()))
    {
        Ar.SetError();
        return;
    }
    if (IndexByteCount > 0)
        Ar.SerializeBytes(IndexData.GetData(), IndexByteCount);

    Ar << bHasBounds;
    Ar << BoundsCenter.X;
    Ar << BoundsCenter.Y;
    Ar << BoundsCenter.Z;
    Ar << BoundsRadius;

    if (Ar.IsLoading() && !Ar.IsError())
    {
        if (!ValidateSourceGeometry()
            || (bHasBounds
                && (!std::isfinite(BoundsCenter.X)
                    || !std::isfinite(BoundsCenter.Y)
                    || !std::isfinite(BoundsCenter.Z)
                    || !std::isfinite(BoundsRadius)
                    || BoundsRadius < 0.0f)))
        {
            Ar.SetError();
            return;
        }
        if (!bHasBounds)
        {
            BoundsCenter = FVector3f::ZeroVector;
            BoundsRadius = 0.0f;
        }
    }
}
