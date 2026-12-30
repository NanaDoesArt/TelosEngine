#include "AssetRegistry.h"

#include "AssetFileFormat.h"
#include "Archive.h"
#include "Logging/Log.h"
#include "Object/ObjectRegistry.h"
#include "Serialization.h"
#include "Misc/ContentStore.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"

#include <string>
#include <string_view>
#include <utility>

namespace
{
    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Unknown asset registry error.");
        return false;
    }

    bool IsValidRegistryPath(const FString& Path)
    {
        const char* Text = Path.CStr();
        const std::size_t Length = static_cast<std::size_t>(Path.Len());
        if (Length < 2 || Text[0] != '/' || Text[Length - 1] == '/')
            return false;

        std::size_t SegmentStart = 1;
        for (std::size_t Index = 1; Index <= Length; ++Index)
        {
            const char Character = Index < Length ? Text[Index] : '/';
            if (Character == '\\' || Character == ':' || Character == '?' ||
                Character == '*' || Character == '"' || Character == '<' ||
                Character == '>' || Character == '|' || Character == '\0' ||
                static_cast<unsigned char>(Character) < 0x20u)
                return false;
            if (Character != '/')
                continue;

            const std::size_t SegmentLength = Index - SegmentStart;
            if (SegmentLength == 0)
                return false;
            const std::string_view Segment(Text + SegmentStart, SegmentLength);
            if (Segment == "." || Segment == ".." ||
                Segment.back() == '.' || Segment.back() == ' ')
                return false;

            std::string DeviceName(Segment);
            const std::size_t Extension = DeviceName.find('.');
            if (Extension != std::string::npos)
                DeviceName.resize(Extension);
            for (char& CharacterValue : DeviceName)
                if (CharacterValue >= 'a' && CharacterValue <= 'z')
                    CharacterValue = static_cast<char>(CharacterValue - 'a' + 'A');

            const bool bNumberedCom = DeviceName.size() == 4 &&
                DeviceName.compare(0, 3, "COM") == 0 &&
                DeviceName[3] >= '1' && DeviceName[3] <= '9';
            const bool bNumberedLpt = DeviceName.size() == 4 &&
                DeviceName.compare(0, 3, "LPT") == 0 &&
                DeviceName[3] >= '1' && DeviceName[3] <= '9';
            if (DeviceName == "CON" || DeviceName == "PRN" ||
                DeviceName == "AUX" || DeviceName == "NUL" ||
                DeviceName == "CONIN$" || DeviceName == "CONOUT$" ||
                bNumberedCom || bNumberedLpt)
                return false;

            SegmentStart = Index + 1;
        }
        return true;
    }

    bool IsWithinPackage(const FString& AssetPath, const FString& PackagePath)
    {
        const std::size_t PrefixLength = static_cast<std::size_t>(PackagePath.Len());
        return AssetPath.Len() > static_cast<int32_t>(PrefixLength) &&
            AssetPath.CStr()[PrefixLength] == '/' &&
            std::string_view(AssetPath.CStr(), PrefixLength) ==
                std::string_view(PackagePath.CStr(), PrefixLength);
    }
}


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
    bool bUseContentStore,
    FString* OutError)
{
    if (OutError)
        OutError->Empty();

    if (!IsValidRegistryPath(PackagePath) || Directory.IsEmpty())
        return SetError(OutError, "The package path or directory is invalid.");

    const FContentStore* Store = bUseContentStore ? &FContentStore::Get() : nullptr;
    if (Store && !Store->IsInitialized())
        return SetError(OutError, "The content store is not initialized.");

    FString CanonicalRoot;
    if (!bUseContentStore)
    {
        if (!FFileSystem::GetCanonicalPath(Directory, CanonicalRoot, OutError) ||
            !FFileSystem::IsDirectory(CanonicalRoot))
            return SetError(OutError, "The asset package directory is not accessible.");
    }

    TArray<FString> RelativeFiles;
    if (bUseContentStore)
    {
        if (!Store->Enumerate(RelativeFiles, FString(".tasset"), FString(), OutError))
            return SetError(OutError, "Could not completely enumerate the asset package.");
    }
    else if (!FFileSystem::EnumerateFilesRecursively(
            CanonicalRoot, FString(".tasset"), RelativeFiles, OutError))
        return SetError(OutError, "Could not completely enumerate the asset package.");

    TMap<FString, FAssetData> DiscoveredAssets;
    for (const FString& RelativeFile : RelativeFiles)
    {
        uint64_t FileSize = 0;
        const FString FullPath = bUseContentStore
            ? RelativeFile
            : FPaths::Combine(CanonicalRoot, RelativeFile);
        const bool bInspectedSize = bUseContentStore
            ? Store->GetFileSize(FullPath, FileSize)
            : FFileSystem::GetFileSize(FullPath, FileSize, OutError);
        if (!bInspectedSize ||
            FileSize == 0 || FileSize > AssetFileFormat::MaximumAssetFileBytes)
            return SetError(OutError, "An asset file is empty, inaccessible, or exceeds the supported size limit.");

        // Only the bounded envelope prefix is needed to build the metadata index.
        // Do not deserialize the object graph or read a potentially multi-gigabyte payload.
        TArray<uint8_t> HeaderBytes;
        const bool bReadPrefix = bUseContentStore
            ? Store->ReadFilePrefix(FullPath, HeaderBytes, 256ull * 1024ull, OutError)
            : FFileSystem::ReadFilePrefix(FullPath, HeaderBytes, 256ull * 1024ull, OutError);
        if (!bReadPrefix)
            return SetError(OutError, "Could not read the asset file header.");

        FMemoryReader Archive(HeaderBytes);
        Archive.SetMaxStringBytes(64ull * 1024ull);
        uint32_t Tag = 0;
        FString StoredAssetPath;
        FString ClassPath;
        Archive << Tag;
        Archive << StoredAssetPath;
        if (!Archive.IsError() && Tag == AssetFileFormat::AssetTag)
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
            StoredAssetPath != AssetPath || ClassPath.IsEmpty() ||
            !IsValidRegistryPath(AssetPath))
            return SetError(OutError, "An asset file has an invalid or mismatched header.");

        FAssetData Data;
        Data.AssetPath = AssetPath;
        Data.PackagePath = PackagePath;
        Data.ClassPath = ClassPath;
        // Filesystem packages store absolute paths for diagnostics and loading;
        // content-store packages keep a content-root-relative virtual path so the
        // same index works for loose Development files and immutable Packaged archives.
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
