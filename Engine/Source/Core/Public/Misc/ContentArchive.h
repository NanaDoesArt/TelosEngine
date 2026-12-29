#pragma once

#include "CoreAPI.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/String.h"

#include <cstdint>

// Packaged content is stored in flat, type-grouped .tpak archives under the
// project's Content/ directory. Each archive is a self-contained immutable
// container with a validated index and per-entry compression/integrity data so
// individual files can be read without extracting the archive.
inline constexpr const char* ContentManifestFileName = "ContentManifest.json";
inline constexpr const char* ContentPackageDescriptorFileName = ".tpackage";

struct FContentArchiveEntryInfo
{
    // Content-root-relative generic path with forward slashes, e.g.
    // "RenderTest/Shaders/Scene.tasset" or "Shaders/ShaderCatalog.json".
    FString Path;
    FString Type;
    FString PersistentID;
    uint64_t Offset = 0;
    uint64_t CompressedSize = 0;
    uint64_t UncompressedSize = 0;
    uint64_t Checksum = 0;
    uint32_t Codec = 0;
    uint32_t Flags = 0;
};

struct FContentArchiveInput
{
    FString Path;
    FString Type;
    FString PersistentID;
    FString SourceFile;
};

class Core_API FContentArchive final
{
public:
    // Builds a new archive from source files. Entries are sorted by virtual path
    // and duplicate paths are rejected. The destination is published atomically.
    static bool Write(
        const FString& ArchivePath,
        const TArray<FContentArchiveInput>& Inputs,
        FString* OutError = nullptr);

    FContentArchive() = default;
    FContentArchive(const FContentArchive&) = delete;
    FContentArchive& operator=(const FContentArchive&) = delete;

    bool Open(const FString& ArchivePath, FString* OutError = nullptr);
    void Close();
    bool IsOpen() const { return bOpen; }
    const FString& GetArchivePath() const { return ArchivePath; }
    const TArray<FContentArchiveEntryInfo>& GetEntries() const { return Entries; }
    const FContentArchiveEntryInfo* FindEntry(const FString& Path) const;

    bool ReadEntry(
        const FString& Path,
        TArray<uint8_t>& OutBytes,
        uint64_t MaximumBytes,
        FString* OutError = nullptr) const;
    bool ReadEntryRange(
        const FString& Path,
        uint64_t Offset,
        uint64_t RequestedBytes,
        TArray<uint8_t>& OutBytes,
        FString* OutError = nullptr) const;
    bool ReadEntryPrefix(
        const FString& Path,
        TArray<uint8_t>& OutBytes,
        uint64_t MaximumBytes,
        FString* OutError = nullptr) const;

private:
    bool ReadEntryUnchecked(
        const FContentArchiveEntryInfo& Entry,
        TArray<uint8_t>& OutBytes,
        FString* OutError) const;

    bool bOpen = false;
    FString ArchivePath;
    uint64_t ArchiveSize = 0;
    TArray<FContentArchiveEntryInfo> Entries;
    TMap<FString, int32_t> EntryIndices;
};

struct FContentManifestArchive
{
    FString Name;
    FString Type;
    int32_t EntryCount = 0;
};

struct FContentManifestData
{
    uint32_t FormatVersion = 1;
    FString PackagePath = "/Project";
    FString ProjectName;
    TArray<FContentManifestArchive> Archives;
};

class Core_API FContentManifest final
{
public:
    static bool LoadFromFile(const FString& ManifestPath, FContentManifestData& OutManifest, FString* OutError = nullptr);
    static bool WriteToFile(const FString& ManifestPath, const FContentManifestData& Manifest, FString* OutError = nullptr);
};
