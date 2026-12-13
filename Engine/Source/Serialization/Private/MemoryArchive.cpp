#include "MemoryArchive.h"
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

    const uint8_t* Source = static_cast<const uint8_t*>(Data);
    uint64_t Appended = 0;
    try
    {
        for (; Appended < Size; ++Appended)
            Bytes.Add(Source[Appended]);
    }
    catch (const std::bad_alloc&)
    {
        SetError();
    }
    catch (const std::length_error&)
    {
        SetError();
    }
    Position += Appended;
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
    for (uint64_t Index = 0; Index < Size; ++Index)
    {
        Destination[Index] = Bytes[static_cast<int32_t>(Position + Index)];
    }
    Position += Size;
}

uint64_t FMemoryReader::GetRemainingBytes() const
{
    const uint64_t Total = static_cast<uint64_t>(Bytes.Num());
    return Position <= Total ? Total - Position : 0;
}
