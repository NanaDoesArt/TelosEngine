#pragma once

#include "Containers/Array.h"
#include <cstddef>
#include <cstdint>

// Self-contained content compression and integrity primitives used by packaged
// content archives. The LZ4 block format was designed by Yann Collet and is
// distributed under the BSD 2-Clause license; this is an independent,
// dependency-free implementation of the same block wire format so packaged
// content can be read in both developer and non-developer engine builds.
namespace TelosContentCodec
{
    inline constexpr uint32_t CodecNone = 0;
    inline constexpr uint32_t CodecLZ4Block = 1;

    uint64_t Fnv1a64(const void* Data, std::size_t Size);

    // Compresses a buffer into an LZ4 block. Returns false only if the input
    // cannot be represented within the platform's container bounds.
    bool CompressLz4Block(const uint8_t* Data, std::size_t Size, TArray<uint8_t>& OutBytes);

    // Decompresses exactly OutSize bytes. Returns false on malformed input,
    // out-of-bounds back-references, or a size mismatch.
    bool DecompressLz4Block(
        const uint8_t* Data,
        std::size_t Size,
        uint8_t* OutData,
        std::size_t OutSize);
}
