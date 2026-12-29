#include "Misc/ContentCodec.h"

#include <cstring>
#include <limits>
#include <vector>

namespace TelosContentCodec
{
    namespace
    {
        constexpr std::size_t HashLog = 14;
        constexpr std::size_t HashSize = 1u << HashLog;
        constexpr int32_t NoMatch = -1;

        uint32_t Hash4(const uint8_t* Data)
        {
            uint32_t Value = 0;
            std::memcpy(&Value, Data, sizeof(Value));
            return (Value * 2654435761u) >> (32 - HashLog);
        }

        void WriteLengthExtension(std::vector<uint8_t>& Out, std::size_t Extra)
        {
            while (Extra >= 255)
            {
                Out.push_back(255);
                Extra -= 255;
            }
            Out.push_back(static_cast<uint8_t>(Extra));
        }

        void EmitSequence(
            std::vector<uint8_t>& Out,
            const uint8_t* Literals,
            std::size_t LiteralCount,
            uint16_t Offset,
            std::size_t MatchLength)
        {
            const std::size_t MatchCode = MatchLength - 4;
            const uint8_t Token = static_cast<uint8_t>(
                (LiteralCount >= 15 ? 15u : static_cast<unsigned>(LiteralCount)) << 4 |
                (MatchCode >= 15 ? 15u : static_cast<unsigned>(MatchCode)));
            Out.push_back(Token);
            if (LiteralCount >= 15)
                WriteLengthExtension(Out, LiteralCount - 15);
            if (LiteralCount > 0)
                Out.insert(Out.end(), Literals, Literals + LiteralCount);
            Out.push_back(static_cast<uint8_t>(Offset & 0xFFu));
            Out.push_back(static_cast<uint8_t>((Offset >> 8) & 0xFFu));
            if (MatchCode >= 15)
                WriteLengthExtension(Out, MatchCode - 15);
        }

        void EmitLastLiterals(
            std::vector<uint8_t>& Out,
            const uint8_t* Literals,
            std::size_t LiteralCount)
        {
            const uint8_t Token = static_cast<uint8_t>(
                (LiteralCount >= 15 ? 15u : static_cast<unsigned>(LiteralCount)) << 4);
            Out.push_back(Token);
            if (LiteralCount >= 15)
                WriteLengthExtension(Out, LiteralCount - 15);
            if (LiteralCount > 0)
                Out.insert(Out.end(), Literals, Literals + LiteralCount);
        }
    }

    uint64_t Fnv1a64(const void* Data, std::size_t Size)
    {
        uint64_t Hash = 14695981039346656037ull;
        const auto* Bytes = static_cast<const uint8_t*>(Data);
        for (std::size_t Index = 0; Index < Size; ++Index)
        {
            Hash ^= Bytes[Index];
            Hash *= 1099511628211ull;
        }
        return Hash;
    }

    bool CompressLz4Block(const uint8_t* Data, std::size_t Size, TArray<uint8_t>& OutBytes)
    {
        OutBytes.Empty();
        if (Size > static_cast<std::size_t>(TArray<uint8_t>::MaxSize))
            return false;
        if (Size == 0)
            return true;

        std::vector<uint8_t> Out;
        Out.reserve(Size + Size / 255 + 16);

        if (Size < 13)
        {
            EmitLastLiterals(Out, Data, Size);
        }
        else
        {
            const uint8_t* const Base = Data;
            const uint8_t* const End = Data + Size;
            const uint8_t* const MatchFindLimit = End - 12;
            const uint8_t* const MatchLimit = End - 5;
            const uint8_t* Anchor = Data;
            const uint8_t* Ip = Data;

            std::vector<int32_t> Table(HashSize, NoMatch);
            while (Ip <= MatchFindLimit)
            {
                const uint32_t Hash = Hash4(Ip);
                const int32_t Candidate = Table[Hash];
                Table[Hash] = static_cast<int32_t>(Ip - Base);

                if (Candidate != NoMatch)
                {
                    const uint8_t* Match = Base + Candidate;
                    const std::size_t Offset = static_cast<std::size_t>(Ip - Match);
                    if (Offset > 0 && Offset <= 65535
                        && std::memcmp(Ip, Match, 4) == 0)
                    {
                        const uint8_t* SequenceStart = Ip;
                        Ip += 4;
                        Match += 4;
                        while (Ip < MatchLimit && *Ip == *Match)
                        {
                            ++Ip;
                            ++Match;
                        }

                        const std::size_t MatchLength =
                            static_cast<std::size_t>(Ip - SequenceStart);
                        EmitSequence(
                            Out, Anchor,
                            static_cast<std::size_t>(SequenceStart - Anchor),
                            static_cast<uint16_t>(Offset), MatchLength);
                        Anchor = Ip;

                        // Seed the hash table around the end of the match so the
                        // next sequence can find nearby repeated data.
                        if (Ip >= Base + 2 && Ip - 2 <= MatchFindLimit)
                        {
                            const uint8_t* Insert = Ip - 2;
                            Table[Hash4(Insert)] =
                                static_cast<int32_t>(Insert - Base);
                        }
                        continue;
                    }
                }
                ++Ip;
            }

            EmitLastLiterals(
                Out, Anchor, static_cast<std::size_t>(End - Anchor));
        }

        if (Out.size() > static_cast<std::size_t>(TArray<uint8_t>::MaxSize))
            return false;
        OutBytes.SetNum(static_cast<int32_t>(Out.size()));
        if (!Out.empty())
            std::memcpy(OutBytes.GetData(), Out.data(), Out.size());
        return true;
    }

    bool DecompressLz4Block(
        const uint8_t* Data,
        std::size_t Size,
        uint8_t* OutData,
        std::size_t OutSize)
    {
        if ((!Data && Size != 0) || (!OutData && OutSize != 0))
            return false;

        std::size_t InputPosition = 0;
        std::size_t OutputPosition = 0;
        while (InputPosition < Size)
        {
            const uint8_t Token = Data[InputPosition++];

            std::size_t LiteralLength = Token >> 4;
            if (LiteralLength == 15)
            {
                for (;;)
                {
                    if (InputPosition >= Size)
                        return false;
                    const uint8_t Extension = Data[InputPosition++];
                    if (LiteralLength > std::numeric_limits<std::size_t>::max() - Extension)
                        return false;
                    LiteralLength += Extension;
                    if (Extension != 255)
                        break;
                }
            }

            if (LiteralLength > Size - InputPosition
                || LiteralLength > OutSize - OutputPosition)
                return false;
            if (LiteralLength > 0)
            {
                std::memcpy(OutData + OutputPosition, Data + InputPosition, LiteralLength);
                InputPosition += LiteralLength;
                OutputPosition += LiteralLength;
            }

            if (InputPosition == Size)
                break;
            if (Size - InputPosition < 2)
                return false;

            const std::size_t Offset = static_cast<std::size_t>(Data[InputPosition])
                | (static_cast<std::size_t>(Data[InputPosition + 1]) << 8);
            InputPosition += 2;
            if (Offset == 0 || Offset > OutputPosition)
                return false;

            std::size_t MatchLength = static_cast<std::size_t>(Token & 0x0Fu) + 4;
            if ((Token & 0x0Fu) == 15)
            {
                for (;;)
                {
                    if (InputPosition >= Size)
                        return false;
                    const uint8_t Extension = Data[InputPosition++];
                    if (MatchLength > std::numeric_limits<std::size_t>::max() - Extension)
                        return false;
                    MatchLength += Extension;
                    if (Extension != 255)
                        break;
                }
            }

            if (MatchLength > OutSize - OutputPosition)
                return false;

            std::size_t MatchPosition = OutputPosition - Offset;
            for (std::size_t Index = 0; Index < MatchLength; ++Index)
                OutData[OutputPosition + Index] = OutData[MatchPosition + Index];
            OutputPosition += MatchLength;
        }

        return OutputPosition == OutSize;
    }
}
