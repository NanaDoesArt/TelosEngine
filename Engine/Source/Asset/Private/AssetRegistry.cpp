#include "AssetRegistry.h"

#include "AssetFileFormat.h"
#include "Archive.h"
#include "Logging/Log.h"
#include "Object/ObjectRegistry.h"
#include "Serialization.h"

#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>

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
            for (char& DeviceCharacter : DeviceName)
                if (DeviceCharacter >= 'a' && DeviceCharacter <= 'z')
                    DeviceCharacter = static_cast<char>(DeviceCharacter - 'a' + 'A');

            const bool bNumberedCom =
                DeviceName.size() == 4 && DeviceName.compare(0, 3, "COM") == 0 &&
                DeviceName[3] >= '1' && DeviceName[3] <= '9';
            const bool bNumberedLpt =
                DeviceName.size() == 4 && DeviceName.compare(0, 3, "LPT") == 0 &&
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

    class FAssetHeaderFileReader final : public FArchive
    {
    public:
        explicit FAssetHeaderFileReader(std::ifstream& InStream) : Stream(InStream)
        {
            SetMaxStringBytes(64ull * 1024ull);
        }

        EArchiveMode GetMode() const override { return EArchiveMode::Loading; }

        void SerializeBytes(void* Data, uint64_t Size) override
        {
            if (IsError())
                return;
            if (Size > static_cast<uint64_t>(std::numeric_limits<std::streamsize>::max()))
            {
                SetError();
                return;
            }

            Stream.read(static_cast<char*>(Data), static_cast<std::streamsize>(Size));
            if (!Stream)
                SetError();
        }

    private:
        std::ifstream& Stream;
    };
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
    FString* OutError)
{
    if (OutError)
        OutError->Empty();

    if (!IsValidRegistryPath(PackagePath) || Directory.IsEmpty())
        return SetError(OutError, "The package path or directory is invalid.");

    std::error_code Error;
    const std::filesystem::path Root =
        std::filesystem::weakly_canonical(std::filesystem::path(Directory.CStr()), Error);
    if (Error || !std::filesystem::is_directory(Root, Error) || Error)
        return SetError(OutError, "The asset package directory is not accessible.");

    TMap<FString, FAssetData> DiscoveredAssets;
    // A registry scan must be complete or fail. Silently skipping an unreadable
    // directory would publish a partial index and make valid assets disappear
    // from discovery until a later refresh.
    std::filesystem::recursive_directory_iterator Iterator(Root, Error);
    const std::filesystem::recursive_directory_iterator End;

    for (; !Error && Iterator != End; Iterator.increment(Error))
    {
        const std::filesystem::directory_entry& Entry = *Iterator;
        if (Entry.is_symlink(Error))
        {
            if (Entry.is_directory(Error))
                Iterator.disable_recursion_pending();
            if (Error)
                break;
            continue;
        }

        if (!Entry.is_regular_file(Error) || Error)
        {
            if (Error)
                break;
            continue;
        }

        if (Entry.path().extension() != ".tasset")
            continue;

        const uint64_t FileSize = Entry.file_size(Error);
        if (Error)
            break;
        if (FileSize == 0 || FileSize > AssetFileFormat::MaximumAssetFileBytes)
        {
            Error = std::make_error_code(std::errc::file_too_large);
            break;
        }

        const std::filesystem::path RelativeFile = Entry.path().lexically_relative(Root);
        std::filesystem::path RelativeAsset = RelativeFile;
        RelativeAsset.replace_extension();

        const std::string RelativeText = RelativeAsset.generic_string();
        if (RelativeText.empty() || RelativeText.starts_with("../"))
        {
            Error = std::make_error_code(std::errc::invalid_argument);
            break;
        }

        const std::string AssetPathText =
            std::string(PackagePath.CStr()) + "/" + RelativeText;
        const FString AssetPath(AssetPathText.c_str());
        if (!IsValidRegistryPath(AssetPath))
        {
            Error = std::make_error_code(std::errc::invalid_argument);
            break;
        }

        std::ifstream Input(Entry.path(), std::ios::binary);
        if (!Input)
        {
            Error = std::make_error_code(std::errc::io_error);
            break;
        }

        FAssetHeaderFileReader Archive(Input);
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

        if (Archive.IsError() || Tag != AssetFileFormat::AssetTag ||
            Version != AssetFileFormat::AssetVersion ||
            StoredAssetPath != AssetPath || ClassPath.IsEmpty())
        {
            Error = std::make_error_code(std::errc::invalid_argument);
            break;
        }

        FAssetData Data;
        Data.AssetPath = AssetPath;
        Data.PackagePath = PackagePath;
        Data.ClassPath = ClassPath;
        Data.FilePath = FString(Entry.path().string().c_str());
        if (DiscoveredAssets.Contains(AssetPath))
        {
            Error = std::make_error_code(std::errc::file_exists);
            break;
        }
        DiscoveredAssets.Add(AssetPath, std::move(Data));
    }

    if (Error)
    {
        if (OutError)
            *OutError = FString(("Could not scan asset package: " + Error.message()).c_str());
        return false;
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
