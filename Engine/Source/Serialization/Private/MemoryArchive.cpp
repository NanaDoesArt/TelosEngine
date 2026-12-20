#include "MemoryArchive.h"
#include <cstring>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>

FMemoryWriter::FMemoryWriter(TArray<uint8_t>& InBytes, bool bAppend)
    : Bytes(InBytes)
{
    if (!bAppend)
    {
        Bytes.Empty();
    }
    Position = static_cast<uint64_t>(Bytes.Num());
}

void FMemoryWriter::SerializeBytes(void* Data, uint64_t Size)
{
    if (IsError() || Size == 0)
    {
        return;
    }

    const uint64_t MaxAppend = static_cast<uint64_t>(std::numeric_limits<int32_t>::max() - Bytes.Num());
    if (!Data || Size > MaxAppend)
    {
        SetError();
        return;
    }

    const uint64_t OriginalCount = static_cast<uint64_t>(Bytes.Num());
    try
    {
        const uint8_t* Source = static_cast<const uint8_t*>(Data);
        TArray<uint8_t> Snapshot;
        const uint8_t* ExistingData = Bytes.GetData();
        if (ExistingData)
        {
            const uintptr_t SourceAddress = reinterpret_cast<uintptr_t>(Source);
            const uintptr_t ExistingAddress = reinterpret_cast<uintptr_t>(ExistingData);
            const uintptr_t ExistingEnd = ExistingAddress + OriginalCount;
            if (SourceAddress >= ExistingAddress && SourceAddress < ExistingEnd)
            {
                const uint64_t SourceOffset = static_cast<uint64_t>(SourceAddress - ExistingAddress);
                if (Size > OriginalCount - SourceOffset)
                {
                    SetError();
                    return;
                }
                Snapshot.SetNum(static_cast<int32_t>(Size));
                std::memcpy(Snapshot.GetData(), Source, static_cast<std::size_t>(Size));
                Source = Snapshot.GetData();
            }
        }

        const uint64_t NewCount = OriginalCount + Size;
        Bytes.SetNum(static_cast<int32_t>(NewCount));
        std::memcpy(Bytes.GetData() + OriginalCount, Source, static_cast<std::size_t>(Size));
    }
    catch (const std::bad_alloc&)
    {
        SetError();
    }
    catch (const std::length_error&)
    {
        SetError();
    }
    if (!IsError())
        Position += Size;
}

FMemoryReader::FMemoryReader(const TArray<uint8_t>& InBytes)
    : Bytes(InBytes)
{
}

void FMemoryReader::SerializeBytes(void* Data, uint64_t Size)
{
    if (IsError() || Size == 0)
    {
        return;
    }

    const uint64_t Available = GetRemainingBytes();
    if (!Data || Size > Available)
    {
        SetError();
        return;
    }

    uint8_t* Destination = static_cast<uint8_t*>(Data);
    std::memmove(Destination, Bytes.GetData() + Position, static_cast<std::size_t>(Size));
    Position += Size;
}

uint64_t FMemoryReader::GetRemainingBytes() const
{
    const uint64_t Total = static_cast<uint64_t>(Bytes.Num());
    return Position <= Total ? Total - Position : 0;
}
