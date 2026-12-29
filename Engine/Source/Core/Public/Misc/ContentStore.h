#pragma once

#include "CoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"

#include <cstdint>

enum class EContentMode : uint8_t
{
    Uninitialized,
    Development,
    Packaged
};

struct FContentFileInfo
{
    FString Path;
    FString Type;
    FString PersistentID;
    uint64_t Size = 0;
};

// One content interface over either:
//   Development: loose files beneath <Project>/Content.
//   Packaged:    immutable flat .tpak archives + ContentManifest.json under
//                <Project>/Content.
//
// Virtual paths are content-root-relative generic paths ("Shaders/Catalog.json").
// The project package spelling "/Project/path" is also accepted and mapped to the
// same content-root-relative path.
class Core_API FContentStore final
{
public:
    static FContentStore& Get();

    // Classifies a content-root-relative path into the packaged archive groups:
    // "Shader", "Asset", "Map", or "Data".
    static const char* ClassifyContentType(const FString& VirtualPath);

    FContentStore();
    ~FContentStore();
    FContentStore(const FContentStore&) = delete;
    FContentStore& operator=(const FContentStore&) = delete;

    // Initializes the active project content root. A ContentManifest.json in the
    // root selects Packaged mode; otherwise Development mode is used.
    bool Initialize(const FString& InContentRoot, FString* OutError = nullptr);
    void Shutdown();

    bool IsInitialized() const;
    EContentMode GetMode() const;
    bool IsPackaged() const;
    bool IsDevelopment() const;
    const FString& GetContentRoot() const;
    const FString& GetManifestPath() const;

    bool Exists(const FString& VirtualPath, bool& OutExists) const;
    bool GetFileInfo(const FString& VirtualPath, FContentFileInfo& OutInfo) const;
    bool GetFileSize(const FString& VirtualPath, uint64_t& OutSize) const;

    bool ReadFile(
        const FString& VirtualPath,
        TArray<uint8_t>& OutBytes,
        uint64_t MaximumBytes,
        FString* OutError = nullptr) const;
    bool ReadFilePrefix(
        const FString& VirtualPath,
        TArray<uint8_t>& OutBytes,
        uint64_t MaximumBytes,
        FString* OutError = nullptr) const;
    bool ReadFileRange(
        const FString& VirtualPath,
        uint64_t Offset,
        uint64_t RequestedBytes,
        TArray<uint8_t>& OutBytes,
        FString* OutError = nullptr) const;

    // Enumerates files in the store. Extension and Type filters are optional.
    bool Enumerate(
        TArray<FString>& OutPaths,
        const FString& Extension = FString(),
        const FString& Type = FString(),
        FString* OutError = nullptr) const;

    // Mutations are accepted only in Development mode. Packaged content is
    // immutable and always rejects these operations.
    bool WriteFile(
        const FString& VirtualPath,
        const TArray<uint8_t>& Bytes,
        FString* OutError = nullptr);
    bool DeleteFile(const FString& VirtualPath, FString* OutError = nullptr);

private:
    struct FImpl;
    FImpl* Impl = nullptr;
};
