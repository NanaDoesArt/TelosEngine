#include "Archive.h"
#include "Serialization.h"
#include <vector>

void FArchive::SerializeString(FString& Value)
{
    uint32_t ByteCount = IsSaving() ? static_cast<uint32_t>(Value.Len()) : 0u;

    if (IsSaving() && static_cast<uint64_t>(Value.Len()) > MaxStringBytes)
    {
        SetError();
        return;
    }

    *this << ByteCount;
    if (IsError()) return;

    if (IsLoading())
    {
        if (ByteCount > MaxStringBytes)
        {
            SetError();
            return;
        }

        std::vector<char> Buffer(static_cast<std::size_t>(ByteCount) + 1u, '\0');
        if (ByteCount != 0) SerializeBytes(Buffer.data(), ByteCount);

        if (!IsError())
        {
            // Preserve embedded null bytes: the length prefix is authoritative, not the first
            // terminator. Constructing from Buffer.data() alone would silently truncate.
            Value = FString(Buffer.data(), static_cast<std::size_t>(ByteCount));
        }
        return;
    }

    if (ByteCount != 0)
    {
        std::vector<char> Buffer(Value.CStr(), Value.CStr() + ByteCount);
        SerializeBytes(Buffer.data(), ByteCount);
    }
}
