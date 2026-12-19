#include "AssetRegistry.h"

#include "AssetFileFormat.h"
#include "Archive.h"
#include "Logging/Log.h"
#include "Object/ObjectRegistry.h"
#include "Serialization.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"


const FAssetData* FAssetRegistry::FindAssetData(const FString& AssetPath) const
{
    FObjectRegistry::Get().CheckGameThread("FAssetRegistry::FindAssetData");
    return AssetsByPath.Find(AssetPath);
}

TArray<FAssetData> FAssetRegistry::GetAssetsInPackage(const FString& PackagePath) const
{
    FObjectRegistry::Get().CheckGameThread("FAssetRegistry::GetAssetsInPackage");
    TArray<FAssetData> Result;
    for (const auto& Entry : AssetsByPath)
    {
        if (Entry.second.PackagePath == PackagePath)
            Result.Add(Entry.second);
    }
    return Result;
}

int32_t FAssetRegistry::GetAssetCount() const
{
    FObjectRegistry::Get().CheckGameThread("FAssetRegistry::GetAssetCount");
    return AssetsByPath.Num();
}

bool FAssetRegistry::RegisterAssetData(
    const FAssetData& AssetData,
    FString* OutError)
{
    if (!IsValidRegistryPath(AssetData.AssetPath) ||
        !IsValidRegistryPath(AssetData.PackagePath) ||
        !IsWithinPackage(AssetData.AssetPath, AssetData.PackagePath) ||
        AssetData.ClassPath.IsEmpty() || AssetData.FilePath.IsEmpty())
        return SetError(OutError, "The asset metadata is incomplete or has an invalid virtual path.");

    if (const FAssetData* Existing = AssetsByPath.Find(AssetData.AssetPath))
    {
        if (Existing->PackagePath != AssetData.PackagePath)
            return SetError(OutError, "Another mounted package already indexes this asset path.");
    }

    AssetsByPath.Add(AssetData.AssetPath, AssetData);
    return true;
}

void FAssetRegistry::UnregisterPackage(const FString& PackagePath)
{
    TArray<FString> RemovePaths;
    for (const auto& Entry : AssetsByPath)
        if (Entry.second.PackagePath == PackagePath)
            RemovePaths.Add(Entry.first);

    for (const FString& AssetPath : RemovePaths)
        AssetsByPath.Remove(AssetPath);
}

bool FAssetRegistry::ScanPackage(
    const FString& PackagePath,
    const FString& Directory,
    FString* OutError)
{
    if (OutError)
        OutError->Empty();

    if (!IsValidRegistryPath(PackagePath) || Directory.IsEmpty())
        return SetError(OutError, "The package path or directory is invalid.");

    FString CanonicalRoot;
    if (!FFileSystem::GetCanonicalPath(Directory, CanonicalRoot, OutError) ||
        !FFileSystem::IsDirectory(CanonicalRoot))
        return SetError(OutError, "The asset package directory is not accessible.");

    TArray<FString> RelativeFiles;
    if (!FFileSystem::EnumerateFilesRecursively(
            CanonicalRoot, FString(".tasset"), RelativeFiles, OutError))
        return SetError(OutError, "Could not completely enumerate the asset package.");

    TMap<FString, FAssetData> DiscoveredAssets;
    for (const FString& RelativeFile : RelativeFiles)
    {
        uint64_t FileSize = 0;
        const FString FullPath = FPaths::Combine(CanonicalRoot, RelativeFile);
        if (!FFileSystem::GetFileSize(FullPath, FileSize, OutError) ||
            FileSize == 0 || FileSize > AssetFileFormat::MaximumAssetFileBytes)
            return SetError(OutError, "An asset file is empty, inaccessible, or exceeds the supported size limit.");

        // Only the bounded envelope prefix is needed to build the metadata index.
        // Do not deserialize the object graph or read a potentially multi-gigabyte payload.
        TArray<uint8_t> HeaderBytes;
        if (!FFileSystem::ReadFilePrefix(FullPath, HeaderBytes, 128ull * 1024ull, OutError))
            return SetError(OutError, "Could not read the asset file header.");

        FMemoryReader Archive(HeaderBytes);
        Archive.SetMaxStringBytes(64ull * 1024ull);
        uint32_t Tag = 0;
        uint32_t Version = 0;
        FString StoredAssetPath;
        FString ClassPath;
        Archive << Tag;
        Archive << Version;
        Archive << StoredAssetPath;
        if (!Archive.IsError() && Tag == AssetFileFormat::AssetTag &&
            Version == AssetFileFormat::AssetVersion)
            Archive << ClassPath;

        std::string RelativeText(RelativeFile.CStr(),
            static_cast<std::size_t>(RelativeFile.Len()));
        constexpr std::string_view AssetExtension = ".tasset";
        if (RelativeText.size() <= AssetExtension.size() ||
            RelativeText.compare(RelativeText.size() - AssetExtension.size(),
                AssetExtension.size(), AssetExtension) != 0)
            return SetError(OutError, "The filesystem returned an invalid asset filename.");
        RelativeText.resize(RelativeText.size() - AssetExtension.size());

        const std::string AssetPathText =
            std::string(PackagePath.CStr()) + "/" + RelativeText;
        const FString AssetPath(AssetPathText.c_str());
        if (Archive.IsError() || Tag != AssetFileFormat::AssetTag ||
            Version != AssetFileFormat::AssetVersion ||
            StoredAssetPath != AssetPath || ClassPath.IsEmpty() ||
            !IsValidRegistryPath(AssetPath))
            return SetError(OutError, "An asset file has an invalid or mismatched header.");

        FAssetData Data;
        Data.AssetPath = AssetPath;
        Data.PackagePath = PackagePath;
        Data.ClassPath = ClassPath;
        Data.FilePath = FullPath;
        if (DiscoveredAssets.Contains(AssetPath))
            return SetError(OutError, "The package contains duplicate asset paths.");
        DiscoveredAssets.Add(AssetPath, std::move(Data));
    }

    // Validate collisions against other mounted packages before replacing this
    // package's previous index. A failed refresh leaves the old index intact.
    for (const auto& Entry : DiscoveredAssets)
    {
        if (const FAssetData* Existing = AssetsByPath.Find(Entry.first))
        {
            if (Existing->PackagePath != PackagePath)
                return SetError(OutError, "Another mounted package already indexes an asset at this path.");
        }
    }

    UnregisterPackage(PackagePath);
    for (const auto& Entry : DiscoveredAssets)
        AssetsByPath.Add(Entry.first, Entry.second);

    TELOS_LOG(LogCore, Info,
        "[AssetRegistry] Indexed {} asset(s) in package '{}'.",
        DiscoveredAssets.Num(), PackagePath.CStr());
    return true;
}
