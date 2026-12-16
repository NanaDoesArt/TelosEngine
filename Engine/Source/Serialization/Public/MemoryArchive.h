#pragma once

#include "SerializationAPI.h"
#include "Archive.h"
#include "Containers/Array.h"
#include <cstdint>

// Writes bytes into a caller-owned array. The array remains owned by the caller and
// must outlive the archive. By default it is cleared when the writer is constructed.
class Serialization_API FMemoryWriter final : public FArchive
{
public:
    explicit FMemoryWriter(TArray<uint8_t>& InBytes, bool bAppend = false);

    EArchiveMode GetMode() const override { return EArchiveMode::Saving; }
    void SerializeBytes(void* Data, uint64_t Size) override;

    uint64_t GetPosition() const { return Position; }

private:
    TArray<uint8_t>& Bytes;
    uint64_t Position = 0;
};

// Reads from a caller-owned immutable byte array. The array must outlive the archive.
// A read past the end marks the archive as failed and does not partially copy the request.
class Serialization_API FMemoryReader final : public FArchive
{
public:
    explicit FMemoryReader(const TArray<uint8_t>& InBytes);

    EArchiveMode GetMode() const override { return EArchiveMode::Loading; }
    void SerializeBytes(void* Data, uint64_t Size) override;

    uint64_t GetPosition() const { return Position; }
    uint64_t GetRemainingBytes() const;
    bool IsAtEnd() const { return Position == static_cast<uint64_t>(Bytes.Num()); }

private:
    const TArray<uint8_t>& Bytes;
    uint64_t Position = 0;
};
