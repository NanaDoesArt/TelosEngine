#include "Archive.h"
#include "Serialization.h"
#include <vector>
#include <limits>
#include <new>
#include <stdexcept>

void FArchive::SerializeString(FString& Value)
{
    const uint64_t StringLength = IsSaving() && Value.Len() > 0
        ? static_cast<uint64_t>(Value.Len())
        : 0u;
    if (IsSaving() &&
        (StringLength > MaxStringBytes ||
         StringLength > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())))
    {
        SetError();
        return;
    }

    uint32_t ByteCount = IsSaving() ? static_cast<uint32_t>(StringLength) : 0u;


    *this << ByteCount;
    if (IsError()) return;

    if (IsLoading())
    {
        if (ByteCount > MaxStringBytes ||
            static_cast<uint64_t>(ByteCount) >=
                static_cast<uint64_t>(std::numeric_limits<std::size_t>::max()))
        {
            SetError();
            return;
        }

        try
        {
            std::vector<char> Buffer(static_cast<std::size_t>(ByteCount) + 1u, '\0');
            if (ByteCount != 0) SerializeBytes(Buffer.data(), ByteCount);

            if (!IsError())
            {
                // Preserve embedded null bytes: the length prefix is authoritative, not the first
                // terminator. Constructing from Buffer.data() alone would silently truncate.
                Value = FString(Buffer.data(), static_cast<std::size_t>(ByteCount));
            }
        }
        catch (const std::bad_alloc&)
        {
            SetError();
        }
        catch (const std::length_error&)
        {
            SetError();
        }
        return;
    }

    if (ByteCount != 0)
    {
        try
        {
            std::vector<char> Buffer(Value.CStr(), Value.CStr() + ByteCount);
            SerializeBytes(Buffer.data(), ByteCount);
        }
        catch (const std::bad_alloc&)
        {
            SetError();
        }
        catch (const std::length_error&)
        {
            SetError();
        }
    }
}
