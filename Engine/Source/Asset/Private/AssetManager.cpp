#include "AssetManager.h"

#include "AssetFileFormat.h"
#include "Logging/Log.h"
#include "Object/ObjectSerialization.h"
#include "Object/ObjectVisitation.h"
#include "Serialization.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace
{
    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Unknown asset error.");
        return false;
    }

    void ClearError(FString* OutError)
    {
        if (OutError)
            OutError->Empty();
    }

    bool IsValidVirtualPath(const FString& Path)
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

            // Reject Windows device names on every platform so the same virtual
            // asset path maps to one ordinary file on all supported hosts.
            std::string DeviceName(Segment);
            const std::size_t Extension = DeviceName.find('.');
            if (Extension != std::string::npos)
                DeviceName.resize(Extension);
            for (char& Character : DeviceName)
                if (Character >= 'a' && Character <= 'z')
                    Character = static_cast<char>(Character - 'a' + 'A');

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

    bool IsPathWithinPackage(const FString& AssetPath, const FString& PackagePath)
    {
        const std::size_t RootLength = static_cast<std::size_t>(PackagePath.Len());
        return AssetPath.Len() > static_cast<int32_t>(RootLength) &&
            std::strncmp(AssetPath.CStr(), PackagePath.CStr(), RootLength) == 0 &&
            AssetPath.CStr()[RootLength] == '/';
    }

    std::filesystem::path MakeAssetFilePath(
        const FString& Directory,
        const FString& RelativePath)
    {
        std::filesystem::path Result(Directory.CStr());
        const std::string_view Relative(RelativePath.CStr(),
            static_cast<std::size_t>(RelativePath.Len()));

        // Build the path one validated segment at a time. Do not pass the
        // virtual path directly to filesystem::path, where separators and
        // traversal components would have platform-specific interpretations.
        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Relative.size(); ++Index)
        {
            if (Index != Relative.size() && Relative[Index] != '/')
                continue;

            Result /= std::string(Relative.substr(SegmentStart, Index - SegmentStart));
            SegmentStart = Index + 1;
        }

        Result += ".tasset";
        return Result;
    }

    void CollectOwnedObjectTree(RObject* Root, std::vector<RObject*>& OutObjects)
    {
        if (!Root)
            return;

        std::unordered_set<RObject*> Seen;
        std::vector<RObject*> Pending{ Root };
        for (size_t Index = 0; Index < Pending.size(); ++Index)
        {
            RObject* Object = Pending[Index];
            if (!Object || !Seen.insert(Object).second)
                continue;

            OutObjects.push_back(Object);
            for (RObject* Child : Object->GetChildren())
                Pending.push_back(Child);
        }
    }

    bool WriteAssetFile(
        const std::filesystem::path& Destination,
        const TArray<uint8_t>& Bytes,
        FString* OutError)
    {
        std::error_code Error;
        std::filesystem::create_directories(Destination.parent_path(), Error);
        if (Error)
            return SetError(OutError, "Could not create the asset directory.");

        std::filesystem::path Temporary = Destination;
        Temporary += ".tmp";

        {
            std::ofstream Output(Temporary, std::ios::binary | std::ios::trunc);
            if (!Output)
                return SetError(OutError, "Could not open the temporary asset file for writing.");

            if (Bytes.Num() > 0)
            {
                Output.write(
                    reinterpret_cast<const char*>(Bytes.GetData()),
                    static_cast<std::streamsize>(Bytes.Num()));
            }
            Output.flush();
            if (!Output)
            {
                Output.close();
                std::filesystem::remove(Temporary, Error);
                return SetError(OutError, "Failed while writing the asset file.");
            }
        }

#ifdef _WIN32
        if (!MoveFileExW(
                Temporary.c_str(),
                Destination.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            std::filesystem::remove(Temporary, Error);
            return SetError(OutError, "Could not atomically publish the asset file.");
        }
#else
        std::filesystem::rename(Temporary, Destination, Error);
        if (Error)
        {
            std::filesystem::remove(Temporary, Error);
            return SetError(OutError, "Could not atomically publish the asset file.");
        }
#endif
        return true;
    }
}

FAssetManager& FAssetManager::Get()
{
    // Like the object registry, keep the service alive until process termination.
    // Its weak handles are harmless during static destruction, and this avoids a
    // cross-module static-destruction-order dependency.
    static FAssetManager* Instance = new FAssetManager();
    return *Instance;
}

bool FAssetManager::MountPackage(
    const FString& PackagePath,
    const FString& Directory,
    FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::MountPackage");

    if (!IsValidVirtualPath(PackagePath))
        return SetError(OutError, "The package has an invalid virtual path.");

    if (Directory.IsEmpty())
        return SetError(OutError, "The package mount directory is empty.");

    if (MountedPackages.Contains(PackagePath))
        return SetError(OutError, "The package namespace is already mounted.");

    // One mounted root owns each virtual namespace subtree. Overlapping roots
    // would cause recursive package scans to index the same .tasset file twice
    // under different package identities, so keep mount namespaces disjoint.
    for (const auto& Entry : MountedPackages)
    {
        if (IsPathWithinPackage(PackagePath, Entry.first) ||
            IsPathWithinPackage(Entry.first, PackagePath))
            return SetError(OutError, "Mounted content package namespaces must not overlap.");
    }

    std::error_code Error;
    const std::filesystem::path RequestedDirectory(Directory.CStr());
    std::filesystem::create_directories(RequestedDirectory, Error);
    if (Error || !std::filesystem::is_directory(RequestedDirectory, Error) || Error)
        return SetError(OutError, "The package mount directory could not be created or accessed.");

    const std::filesystem::path CanonicalDirectory =
        std::filesystem::weakly_canonical(RequestedDirectory, Error);
    if (Error)
        return SetError(OutError, "The package mount directory could not be normalized.");

    // Content packages are separate RPackage roots. They must not borrow the
    // module package for the code that happens to implement a given asset type.
    RPackage* Package = Registry.CreateContentPackage(PackagePath);
    if (!Package)
        return SetError(OutError, "The object runtime could not create the content package.");

    // Object graph records preserve the Outer identity of referenced subobjects.
    // Give the content package a stable identity across process restarts so those
    // records can restore their Outer relationship to this newly-created root.
    const std::filesystem::path PackageFile = CanonicalDirectory / ".tpackage";
    bool bCreatedPackageDescriptor = false;
    if (std::filesystem::exists(PackageFile, Error) && !Error)
    {
        const uint64_t FileSize = std::filesystem::file_size(PackageFile, Error);
        if (Error || FileSize == 0 || FileSize > 64ull * 1024ull)
        {
            Registry.DestroyContentPackage(Package);
            return SetError(OutError, "The package descriptor is missing, empty, or too large.");
        }

        TArray<uint8_t> Bytes;
        Bytes.SetNum(static_cast<int32_t>(FileSize));
        std::ifstream Input(PackageFile, std::ios::binary);
        if (!Input)
        {
            Registry.DestroyContentPackage(Package);
            return SetError(OutError, "Could not open the package descriptor.");
        }
        Input.read(reinterpret_cast<char*>(Bytes.GetData()),
            static_cast<std::streamsize>(FileSize));
        if (!Input)
        {
            Registry.DestroyContentPackage(Package);
            return SetError(OutError, "Could not read the complete package descriptor.");
        }

        FMemoryReader Archive(Bytes);
        uint32_t Tag = 0;
        uint32_t Version = 0;
        FString StoredPackagePath;
        FString PersistentID;
        Archive << Tag;
        Archive << Version;
        Archive << StoredPackagePath;
        Archive << PersistentID;

        if (Archive.IsError() || !Archive.IsAtEnd() ||
            Tag != AssetFileFormat::PackageTag || Version != AssetFileFormat::PackageVersion ||
            StoredPackagePath != PackagePath || PersistentID.IsEmpty() ||
            !Registry.RestorePersistentID(Package, PersistentID))
        {
            Registry.DestroyContentPackage(Package);
            return SetError(OutError, "The package descriptor is invalid or its persistent identity is already in use.");
        }
    }
    else if (Error)
    {
        Registry.DestroyContentPackage(Package);
        return SetError(OutError, "Could not inspect the package descriptor.");
    }
    else
    {
        TArray<uint8_t> Bytes;
        FMemoryWriter Archive(Bytes);
        uint32_t Tag = AssetFileFormat::PackageTag;
        uint32_t Version = AssetFileFormat::PackageVersion;
        FString StoredPackagePath = PackagePath;
        FString PersistentID = Package->GetPersistentID();
        Archive << Tag;
        Archive << Version;
        Archive << StoredPackagePath;
        Archive << PersistentID;
        if (Archive.IsError() || !WriteAssetFile(PackageFile, Bytes, OutError))
        {
            Registry.DestroyContentPackage(Package);
            if (OutError && OutError->IsEmpty())
                *OutError = FString("Could not write the package descriptor.");
            return false;
        }
        bCreatedPackageDescriptor = true;
    }

    const FString CanonicalDirectoryString(CanonicalDirectory.string().c_str());
    if (!AssetRegistry.ScanPackage(PackagePath, CanonicalDirectoryString, OutError))
    {
        // A failed mount must not leave behind a descriptor that makes a later
        // attempt look like an already-initialized package.
        if (bCreatedPackageDescriptor)
            std::filesystem::remove(PackageFile, Error);
        Registry.DestroyContentPackage(Package);
        return false;
    }

    FMountedPackage Mount;
    Mount.Package = Package;
    Mount.Directory = CanonicalDirectoryString;
    MountedPackages.Add(PackagePath, std::move(Mount));

    TELOS_LOG(LogCore, Info,
        "[Asset] Mounted content package '{}' at '{}'.",
        PackagePath.CStr(), CanonicalDirectory.string().c_str());
    return true;
}

bool FAssetManager::UnmountPackage(
    const FString& PackagePath,
    bool bUnloadAssets,
    FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::UnmountPackage");

    const FMountedPackage* Mount = MountedPackages.Find(PackagePath);
    if (!Mount)
        return SetError(OutError, "The package namespace is not mounted.");

    RPackage* Package = Mount->Package.Get();
    if (!Package || !Registry.IsRegisteredInstance(Package) ||
        Registry.FindPackageByPath(PackagePath) != Package)
        return SetError(OutError, "The mounted content package is no longer registered.");

    if (HasExternalReferencesToPackage(Package))
        return SetError(OutError, "Another loaded asset has a hard object reference into this package.");

    std::vector<RObject*> PackageObjects;
    CollectOwnedObjectTree(Package, PackageObjects);
    for (RObject* Object : PackageObjects)
    {
        if (Registry.GetSharedReferenceCount(Object) > 0)
            return SetError(OutError,
                "The package contains an object pinned by TSharedObjectPtr. Release those handles before unmounting.");
    }

    if (HasAssetsInPackage(Package) && !bUnloadAssets)
        return SetError(OutError, "The package still contains assets. Unload them before unmounting.");

    // Unmounting with bUnloadAssets tears down the package hierarchy as one
    // operation. Do not unload assets one at a time here: they may reference one
    // another, and package destruction is the correct boundary for this graph.
    // Mounted namespace roots do not overlap, so the virtual path prefix
    // identifies every cache entry from this package, including expired weak
    // entries whose objects were destroyed outside the asset manager.
    TArray<FString> PackageAssets;
    for (const auto& Entry : LoadedAssets)
        if (IsPathWithinPackage(Entry.first, PackagePath))
            PackageAssets.Add(Entry.first);
    for (const FString& AssetPath : PackageAssets)
        LoadedAssets.Remove(AssetPath);

    if (!Registry.DestroyContentPackage(Package))
        return SetError(OutError, "The object runtime refused to destroy the content package.");

    MountedPackages.Remove(PackagePath);
    AssetRegistry.UnregisterPackage(PackagePath);
    TELOS_LOG(LogCore, Info, "[Asset] Unmounted content package '{}'.", PackagePath.CStr());
    return true;
}

bool FAssetManager::IsPackageMounted(const FString& PackagePath) const
{
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::IsPackageMounted");

    const FMountedPackage* Mount = MountedPackages.Find(PackagePath);
    RPackage* Package = Mount ? Mount->Package.Get() : nullptr;
    return Package && Registry.IsRegisteredInstance(Package) &&
        Registry.FindPackageByPath(PackagePath) == Package;
}

bool FAssetManager::RefreshPackage(const FString& PackagePath, FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry::Get().CheckGameThread("FAssetManager::RefreshPackage");

    const FMountedPackage* Mount = MountedPackages.Find(PackagePath);
    if (!Mount || !IsPackageMounted(PackagePath))
        return SetError(OutError, "The requested content package is not mounted.");

    RPackage* Package = Mount->Package.Get();
    if (HasAssetsInPackage(Package))
        return SetError(OutError, "Refresh requires the package's loaded assets to be unloaded first.");

    return AssetRegistry.ScanPackage(PackagePath, Mount->Directory, OutError);
}

RAsset* FAssetManager::CreateAsset(
    const FString& AssetPath,
    const FClassInfo* AssetClass,
    FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::CreateAsset");

    if (!IsValidVirtualPath(AssetPath))
    {
        SetError(OutError, "The asset path is invalid.");
        return nullptr;
    }

    const FClassInfo* AssetBaseClass = Registry.FindClass(RAsset::StaticClassName());
    if (!AssetBaseClass)
    {
        SetError(OutError, "RAsset is not registered.");
        return nullptr;
    }

    if (!AssetClass || !Registry.IsRegisteredClass(AssetClass) ||
        !AssetClass->IsChildOf(AssetBaseClass))
    {
        SetError(OutError, "The requested class is not a registered RAsset subclass.");
        return nullptr;
    }

    if (AssetClass->GetTypeInfo()->Metadata.Has("Abstract"))
    {
        SetError(OutError, "Cannot create an asset instance of an abstract class.");
        return nullptr;
    }

    if (RAsset* Existing = FindLoadedAsset(AssetPath))
    {
        (void)Existing;
        SetError(OutError, "An asset with this path is already loaded.");
        return nullptr;
    }
    if (AssetRegistry.FindAssetData(AssetPath))
    {
        SetError(OutError, "An asset is already registered at this path; load it instead.");
        return nullptr;
    }

    FString PackagePath;
    FString RelativePath;
    const FMountedPackage* Mount =
        FindMountForAssetPath(AssetPath, PackagePath, RelativePath);
    if (!Mount || RelativePath.IsEmpty())
    {
        SetError(OutError, "No mounted package contains the requested asset path.");
        return nullptr;
    }

    RPackage* Package = Mount->Package.Get();
    if (!Package || !Registry.IsRegisteredInstance(Package) ||
        Registry.FindPackageByPath(PackagePath) != Package)
    {
        SetError(OutError, "The content package is no longer registered.");
        return nullptr;
    }

    const std::filesystem::path FilePath = MakeAssetFilePath(Mount->Directory, RelativePath);
    std::error_code Error;
    if (std::filesystem::exists(FilePath, Error))
    {
        SetError(OutError, "An asset file already exists at this path; load it instead.");
        return nullptr;
    }
    if (Error)
    {
        SetError(OutError, "Could not inspect the requested asset file path.");
        return nullptr;
    }

    // NewObject uses the normal object registry construction path, including
    // abstract-class rejection and the content package as the ownership root.
    RAsset* Asset = NewObject<RAsset>(Package, AssetClass);
    if (!Asset)
    {
        SetError(OutError, "The object runtime could not construct the requested asset class.");
        return nullptr;
    }

    Asset->SetAssetPath(AssetPath);
    LoadedAssets.Add(AssetPath, TWeakObjectPtr<RAsset>(Asset));
    return Asset;
}

bool FAssetManager::SaveAsset(RAsset* Asset, FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry::Get().CheckGameThread("FAssetManager::SaveAsset");

    if (!Asset || !Asset->HasAssetPath())
        return SetError(OutError, "The asset has no assigned asset path.");

    return SaveAsset(Asset, Asset->GetAssetPath(), OutError);
}

bool FAssetManager::SaveAsset(
    RAsset* Asset,
    const FString& AssetPath,
    FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::SaveAsset");

    if (!Asset || !Registry.IsRegisteredInstance(Asset) || Registry.IsPendingDestroy(Asset))
        return SetError(OutError, "Cannot save a null, unregistered or pending-destroy asset.");

    if (!IsValidVirtualPath(AssetPath))
        return SetError(OutError, "The asset path is invalid.");

    if (HasExternalObjectReferences(Asset))
        return SetError(OutError,
            "The asset object graph contains a hard reference outside its owned Outer tree. "
            "Use FAssetReference for independently addressable asset dependencies.");

    RPackage* Package = Asset->GetPackage();
    if (!Package || Asset->GetOuter() != Package)
        return SetError(OutError, "An addressable asset must be a direct child of an RPackage.");

    FString PackagePath;
    FString RelativePath;
    const FMountedPackage* Mount =
        FindMountForAssetPath(AssetPath, PackagePath, RelativePath);
    if (!Mount || Mount->Package.Get() != Package ||
        Package->GetPackagePath() != PackagePath)
        return SetError(OutError, "The asset path is not inside its owning mounted package.");

    if (!IsValidVirtualPath(PackagePath) || RelativePath.IsEmpty())
        return SetError(OutError, "The asset path does not identify an asset within the package.");

    const FString PreviousPath = Asset->AssetPath;
    if (!PreviousPath.IsEmpty() && PreviousPath != AssetPath)
        return SetError(OutError, "Changing an existing asset path requires an explicit rename operation.");

    if (RAsset* Existing = FindLoadedAsset(AssetPath);
        Existing && Existing != Asset)
        return SetError(OutError, "A different live asset already uses this asset path.");

    if (const FAssetData* ExistingData = AssetRegistry.FindAssetData(AssetPath);
        ExistingData && ExistingData->PackagePath != PackagePath)
        return SetError(OutError, "Another mounted package already owns this asset path.");

    if (PreviousPath.IsEmpty() && AssetRegistry.FindAssetData(AssetPath))
        return SetError(OutError, "An asset is already registered at this path; load it before saving.");

    const std::filesystem::path FilePath = MakeAssetFilePath(Mount->Directory, RelativePath);
    if (PreviousPath.IsEmpty())
    {
        std::error_code FileError;
        if (std::filesystem::exists(FilePath, FileError))
            return SetError(OutError, "An asset file already exists at this path; load it before saving.");
        if (FileError)
            return SetError(OutError, "Could not inspect the destination asset file.");
    }

    Asset->SetAssetPath(AssetPath);

    TArray<uint8_t> Bytes;
    FMemoryWriter Archive(Bytes);
    uint32_t Tag = AssetFileFormat::AssetTag;
    uint32_t Version = AssetFileFormat::AssetVersion;
    FString StoredPath = AssetPath;
    FString StoredClassPath = Asset->GetClass()->GetPath();
    Archive << Tag;
    Archive << Version;
    Archive << StoredPath;
    Archive << StoredClassPath;

    if (!Archive.IsError() && !SaveObjectGraph(Archive, Asset))
        Archive.SetError();

    if (Archive.IsError())
    {
        Asset->SetAssetPath(PreviousPath);
        return SetError(OutError, "Object graph serialization failed while saving the asset.");
    }

    if (!WriteAssetFile(FilePath, Bytes, OutError))
    {
        Asset->SetAssetPath(PreviousPath);
        return false;
    }

    FAssetData AssetData;
    AssetData.AssetPath = AssetPath;
    AssetData.PackagePath = PackagePath;
    AssetData.ClassPath = StoredClassPath;
    AssetData.FilePath = FString(FilePath.string().c_str());
    if (!AssetRegistry.RegisterAssetData(AssetData, OutError))
    {
        TELOS_LOG(LogCore, Error,
            "[Asset] Saved '{}' but could not update its metadata registry entry: {}",
            AssetPath.CStr(), OutError ? OutError->CStr() : "unknown error");
        return false;
    }

    IndexLoadedAssetsInMountedPackages();
    TELOS_LOG(LogCore, Verbose, "[Asset] Saved '{}' to '{}'.",
        AssetPath.CStr(), FilePath.string().c_str());
    return true;
}

RAsset* FAssetManager::LoadAsset(
    const FString& AssetPath,
    const FClassInfo* RequiredBaseClass,
    FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::LoadAsset");

    if (!IsValidVirtualPath(AssetPath))
    {
        SetError(OutError, "The requested asset path is invalid.");
        return nullptr;
    }

    const FClassInfo* AssetClass = Registry.FindClass(RAsset::StaticClassName());
    if (!AssetClass)
    {
        SetError(OutError, "RAsset is not registered.");
        return nullptr;
    }

    if (!RequiredBaseClass)
        RequiredBaseClass = AssetClass;

    if (!Registry.IsRegisteredClass(RequiredBaseClass) ||
        !RequiredBaseClass->IsChildOf(AssetClass))
    {
        SetError(OutError, "The requested class is not a registered RAsset base class.");
        return nullptr;
    }

    if (RAsset* Existing = FindLoadedAsset(AssetPath))
    {
        if (!Existing->IsA(RequiredBaseClass))
        {
            SetError(OutError, "The loaded asset does not satisfy the requested class.");
            return nullptr;
        }
        return Existing;
    }

    FString PackagePath;
    FString RelativePath;
    const FMountedPackage* Mount =
        FindMountForAssetPath(AssetPath, PackagePath, RelativePath);
    if (!Mount || RelativePath.IsEmpty())
    {
        SetError(OutError, "No mounted package contains the requested asset path.");
        return nullptr;
    }

    RPackage* Package = Mount->Package.Get();
    if (!Package)
    {
        SetError(OutError, "The package owning this mount is no longer alive.");
        return nullptr;
    }

    const FAssetData* AssetData = AssetRegistry.FindAssetData(AssetPath);
    if (!AssetData || AssetData->PackagePath != PackagePath)
    {
        SetError(OutError, "The asset is not present in the mounted package registry. Refresh the package after external changes.");
        return nullptr;
    }

    const std::filesystem::path FilePath(AssetData->FilePath.CStr());
    std::error_code Error;
    const uint64_t FileSize = std::filesystem::file_size(FilePath, Error);
    if (Error || FileSize == 0 || FileSize > AssetFileFormat::MaximumAssetFileBytes ||
        FileSize > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
    {
        SetError(OutError, "The asset file is missing, empty, or exceeds the supported size limit.");
        return nullptr;
    }

    TArray<uint8_t> Bytes;
    Bytes.SetNum(static_cast<int32_t>(FileSize));
    std::ifstream Input(FilePath, std::ios::binary);
    if (!Input)
    {
        SetError(OutError, "Could not open the asset file.");
        return nullptr;
    }

    Input.read(
        reinterpret_cast<char*>(Bytes.GetData()),
        static_cast<std::streamsize>(FileSize));
    if (!Input)
    {
        SetError(OutError, "Could not read the complete asset file.");
        return nullptr;
    }

    FMemoryReader Archive(Bytes);
    uint32_t Tag = 0;
    uint32_t Version = 0;
    FString StoredPath;
    FString StoredClassPath;
    Archive << Tag;
    Archive << Version;
    Archive << StoredPath;
    Archive << StoredClassPath;

    if (Archive.IsError() || Tag != AssetFileFormat::AssetTag ||
        Version != AssetFileFormat::AssetVersion || StoredPath != AssetPath ||
        StoredClassPath.IsEmpty() || StoredClassPath != AssetData->ClassPath)
    {
        SetError(OutError, "The asset file header is invalid or does not match its registry metadata.");
        return nullptr;
    }

    RObject* RootObject = nullptr;
    const bool bGraphLoaded =
        LoadObjectGraph(Archive, RootObject, Package, RequiredBaseClass);
    if (!bGraphLoaded || Archive.IsError() || !Archive.IsAtEnd())
    {
        // LoadObjectGraph rolls back failed reconstructions. A successful graph
        // followed by trailing/corrupt envelope data is still a failed asset load,
        // so release its newly-created root and its Outer-owned object tree.
        if (RootObject && Registry.IsRegisteredInstance(RootObject))
            Destroy(RootObject);
        SetError(OutError, "The asset object graph could not be restored cleanly.");
        return nullptr;
    }

    RAsset* Asset = Cast<RAsset>(RootObject);
    if (!Asset || Asset->GetOuter() != Package ||
        Asset->GetPackage() != Package || Asset->GetAssetPath() != AssetPath ||
        Asset->GetClass()->GetPath() != StoredClassPath)
    {
        if (RootObject)
            Destroy(RootObject);
        SetError(OutError, "The restored object class or ownership does not match the asset header.");
        return nullptr;
    }

    IndexLoadedAssetsInMountedPackages();
    TELOS_LOG(LogCore, Verbose, "[Asset] Loaded '{}' from '{}'.",
        AssetPath.CStr(), FilePath.string().c_str());
    return Asset;
}

RAsset* FAssetManager::FindLoadedAsset(const FString& AssetPath) const
{
    FObjectRegistry::Get().CheckGameThread("FAssetManager::FindLoadedAsset");
    const TWeakObjectPtr<RAsset>* Found = LoadedAssets.Find(AssetPath);
    return Found ? Found->Get() : nullptr;
}

bool FAssetManager::HasExternalObjectReferences(const RAsset* Asset) const
{
    if (!Asset)
        return false;

    std::vector<RObject*> AssetObjects;
    CollectOwnedObjectTree(const_cast<RAsset*>(Asset), AssetObjects);
    std::unordered_set<const RObject*> OwnedObjects(
        AssetObjects.begin(), AssetObjects.end());

    struct FAssetGraphCheck
    {
        const std::unordered_set<const RObject*>* OwnedObjects = nullptr;
        bool bHasExternalReference = false;
    } Check{ &OwnedObjects, false };

    const auto VisitReference = [](RObject* Referenced, const FPropertyInfo&, void* Context)
    {
        auto* State = static_cast<FAssetGraphCheck*>(Context);
        if (Referenced && !State->OwnedObjects->contains(Referenced))
            State->bHasExternalReference = true;
    };

    for (RObject* Object : AssetObjects)
    {
        const FClassInfo* Class = Object ? Object->GetClass() : nullptr;
        if (!Class || !Class->GetTypeInfo())
            return true;

        ObjectVisitation::VisitEngineReferencesWithContext(
            *Class->GetTypeInfo(),
            Object->GetReflectionAddress(),
            VisitReference,
            &Check);

        if (Check.bHasExternalReference)
            return true;
    }

    return false;
}

bool FAssetManager::HasAssetsInPackage(const RPackage* Package) const
{
    if (!Package)
        return false;

    std::vector<RObject*> PackageTree;
    CollectOwnedObjectTree(const_cast<RPackage*>(Package), PackageTree);
    for (RObject* Object : PackageTree)
        if (Object != Package && Cast<RAsset>(Object))
            return true;
    return false;
}

bool FAssetManager::HasExternalReferencesToPackage(
    const RPackage* Package) const
{
    if (!Package)
        return false;

    std::vector<RObject*> PackageTree;
    CollectOwnedObjectTree(const_cast<RPackage*>(Package), PackageTree);
    std::unordered_set<const RObject*> PackageObjects(
        PackageTree.begin(), PackageTree.end());

    struct FPackageReferenceCheck
    {
        const std::unordered_set<const RObject*>* PackageObjects = nullptr;
        bool bReferenced = false;
    } Check{ &PackageObjects, false };

    const auto VisitReference = [](RObject* Referenced, const FPropertyInfo&, void* Context)
    {
        auto* State = static_cast<FPackageReferenceCheck*>(Context);
        if (Referenced && State->PackageObjects->contains(Referenced))
            State->bReferenced = true;
    };

    for (const auto& Entry : LoadedAssets)
    {
        RAsset* Owner = Entry.second.Get();
        if (!Owner || Owner->GetPackage() == Package)
            continue;

        std::vector<RObject*> OwnerTree;
        CollectOwnedObjectTree(Owner, OwnerTree);
        for (RObject* Object : OwnerTree)
        {
            const FClassInfo* Class = Object ? Object->GetClass() : nullptr;
            if (Class && Class->GetTypeInfo())
            {
                ObjectVisitation::VisitEngineReferencesWithContext(
                    *Class->GetTypeInfo(),
                    Object->GetReflectionAddress(),
                    VisitReference,
                    &Check);
            }

            if (Check.bReferenced)
                return true;
        }
    }

    return false;
}

void FAssetManager::IndexLoadedAssetsInMountedPackages()
{
    // Index the addressable root assets present under every mounted content
    // package after graph restoration. This keeps the path cache consistent with
    // the object runtime even when a package graph restores multiple top-level
    // assets as part of one archive operation.
    for (const auto& MountEntry : MountedPackages)
    {
        RPackage* Package = MountEntry.second.Package.Get();
        if (!Package)
            continue;

        TArray<RObject*> Pending;
        for (RObject* Child : Package->GetChildren())
            Pending.Add(Child);

        for (int32_t Index = 0; Index < Pending.Num(); ++Index)
        {
            RObject* Object = Pending[Index];
            if (!Object)
                continue;

            if (RAsset* Asset = Cast<RAsset>(Object))
            {
                // Only direct children of the mounted package are independently
                // addressable assets. Nested RAsset-derived objects are asset
                // subobjects and must not claim their own virtual paths.
                if (Asset->GetOuter() == Package && Asset->HasAssetPath() &&
                    IsPathWithinPackage(Asset->GetAssetPath(), Package->GetPackagePath()))
                {
                    LoadedAssets.Add(Asset->GetAssetPath(), TWeakObjectPtr<RAsset>(Asset));
                }
            }

            for (RObject* Child : Object->GetChildren())
                Pending.Add(Child);
        }
    }
}

bool FAssetManager::UnloadAsset(const FString& AssetPath)
{
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::UnloadAsset");
    TWeakObjectPtr<RAsset>* Found = LoadedAssets.Find(AssetPath);
    if (!Found)
        return false;

    RAsset* Asset = Found->Get();
    if (!Asset)
    {
        LoadedAssets.Remove(AssetPath);
        return false;
    }

    std::vector<RObject*> AssetTree;
    CollectOwnedObjectTree(Asset, AssetTree);
    std::unordered_set<const RObject*> AssetObjects(
        AssetTree.begin(), AssetTree.end());

    // Do not begin deferred destruction while any object in the asset's owned
    // tree is pinned. Otherwise the path would disappear while a pending object
    // still occupies its PersistentID.
    for (RObject* Object : AssetTree)
    {
        if (Registry.GetSharedReferenceCount(Object) > 0)
        {
            TELOS_LOG(LogCore, Warning,
                "[Asset] Refusing to unload '{}': object '{}' in its owned tree is pinned by TSharedObjectPtr.",
                AssetPath.CStr(), Object->GetClassName());
            return false;
        }
    }

    // A live asset must not be destroyed while another loaded asset has a
    // reflected object reference to the asset or one of its owned subobjects.
    // Path-backed FAssetReference values do not count: they remain resolvable
    // after the target is unloaded.
    struct FReferenceCheck
    {
        const std::unordered_set<const RObject*>* TargetObjects = nullptr;
        bool bReferenced = false;
    } Check{ &AssetObjects, false };

    const auto VisitReference = [](RObject* Referenced, const FPropertyInfo&, void* Context)
    {
        auto* State = static_cast<FReferenceCheck*>(Context);
        if (Referenced && State->TargetObjects->contains(Referenced))
            State->bReferenced = true;
    };

    for (const auto& Entry : LoadedAssets)
    {
        if (Entry.first == AssetPath)
            continue;

        RAsset* Owner = Entry.second.Get();
        if (!Owner)
            continue;

        std::vector<RObject*> OwnerTree;
        CollectOwnedObjectTree(Owner, OwnerTree);
        for (RObject* Object : OwnerTree)
        {
            const FClassInfo* Class = Object ? Object->GetClass() : nullptr;
            if (Class && Class->GetTypeInfo())
            {
                ObjectVisitation::VisitEngineReferencesWithContext(
                    *Class->GetTypeInfo(),
                    Object->GetReflectionAddress(),
                    VisitReference,
                    &Check);
            }

            if (Check.bReferenced)
            {
                TELOS_LOG(LogCore, Warning,
                    "[Asset] Refusing to unload '{}': loaded asset '{}' or one of its subobjects still references its object tree.",
                    AssetPath.CStr(), Entry.first.CStr());
                return false;
            }
        }
    }

    LoadedAssets.Remove(AssetPath);
    Destroy(Asset);
    return true;
}

void FAssetManager::UnloadAll()
{
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FAssetManager::UnloadAll");

    // Unload at package granularity. Assets in one package can reference one
    // another, so destroying them one at a time would reject valid package-wide
    // teardown when the graph contains cycles. Repeat while progress is made so
    // a package that was initially referenced by another mount can be released
    // after that other mount has been destroyed.
    while (!MountedPackages.IsEmpty())
    {
        TArray<FString> PackagePaths;
        for (const auto& Entry : MountedPackages)
            PackagePaths.Add(Entry.first);

        bool bMadeProgress = false;
        for (const FString& PackagePath : PackagePaths)
        {
            if (!MountedPackages.Contains(PackagePath))
                continue;

            FString Error;
            if (UnmountPackage(PackagePath, true, &Error))
            {
                bMadeProgress = true;
            }
            else
            {
                TELOS_LOG(LogCore, Warning,
                    "[Asset] Could not unmount '{}' during UnloadAll(): {}",
                    PackagePath.CStr(), Error.CStr());
            }
        }

        if (!bMadeProgress)
        {
            TELOS_LOG(LogCore, Error,
                "[Asset] UnloadAll stopped because the remaining mounted packages have external hard references.");
            break;
        }
    }

    TArray<FString> StaleAssets;
    for (const auto& Entry : LoadedAssets)
        if (!Entry.second.Get())
            StaleAssets.Add(Entry.first);
    for (const FString& AssetPath : StaleAssets)
        LoadedAssets.Remove(AssetPath);
}

const FAssetManager::FMountedPackage* FAssetManager::FindMountForAssetPath(
    const FString& AssetPath,
    FString& OutPackagePath,
    FString& OutRelativePath) const
{
    const FMountedPackage* BestMount = nullptr;
    std::size_t BestLength = 0;

    for (const auto& Entry : MountedPackages)
    {
        const FString& PackagePath = Entry.first;
        if (!IsPathWithinPackage(AssetPath, PackagePath))
            continue;

        const std::size_t Length = static_cast<std::size_t>(PackagePath.Len());
        if (Length > BestLength)
        {
            BestLength = Length;
            BestMount = &Entry.second;
            OutPackagePath = PackagePath;
            OutRelativePath = FString(AssetPath.CStr() + Length + 1);
        }
    }

    return BestMount;
}
