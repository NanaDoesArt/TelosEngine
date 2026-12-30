#include "Misc/ContentStore.h"

#include "Misc/ContentArchive.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Content store operation failed.");
        return false;
    }

    void ClearError(FString* OutError)
    {
        if (OutError)
            OutError->Empty();
    }

    bool NormalizeVirtualPath(const FString& Input, FString& OutRelative, FString* OutError)
    {
        OutRelative.Empty();
        std::string Path(Input.CStr(), static_cast<std::size_t>(Input.Len()));
        if (Path.empty())
            return SetError(OutError, "The content path is empty.");
        for (char& Character : Path)
            if (Character == '\\')
                Character = '/';
        while (!Path.empty() && Path.front() == '/')
            Path.erase(Path.begin());
        if (Path.empty())
            return SetError(OutError, "The content path does not name a file.");

        constexpr std::string_view ProjectPrefix = "Project/";
        if (Path.size() > ProjectPrefix.size()
            && std::string_view(Path).substr(0, ProjectPrefix.size()) == ProjectPrefix)
        {
            Path.erase(0, ProjectPrefix.size());
        }
        if (Path.empty() || Path.size() > 1024 || Path.front() == '/' || Path.back() == '/')
            return SetError(OutError, "The content path is invalid.");

        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Path.size(); ++Index)
        {
            if (Index != Path.size() && Path[Index] != '/')
                continue;
            const std::string_view Segment(Path.data() + SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return SetError(OutError, "The content path contains an invalid segment.");
            if (Segment.back() == '.' || Segment.back() == ' ')
                return SetError(OutError, "The content path contains an invalid segment.");
            for (const unsigned char Character : Segment)
            {
                if (Character < 0x20u || Character == ':' || Character == '?' ||
                    Character == '*' || Character == '"' || Character == '<' ||
                    Character == '>' || Character == '|')
                    return SetError(OutError, "The content path contains an unsupported character.");
            }
            SegmentStart = Index + 1;
        }
        OutRelative = FString(Path.c_str());
        return true;
    }

    FString BuildFilesystemPath(const FString& Root, const FString& Relative)
    {
        FString Result = Root;
        const std::string_view Text(Relative.CStr(), static_cast<std::size_t>(Relative.Len()));
        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Text.size(); ++Index)
        {
            if (Index != Text.size() && Text[Index] != '/')
                continue;
            const std::string Segment(Text.substr(SegmentStart, Index - SegmentStart));
            Result = FPaths::Combine(Result, FString(Segment.c_str()));
            SegmentStart = Index + 1;
        }
        return Result;
    }

    bool EndsWithExtension(const FString& Path, const FString& Extension)
    {
        if (Extension.IsEmpty())
            return true;
        const std::string_view Text(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        const std::string_view Suffix(Extension.CStr(), static_cast<std::size_t>(Extension.Len()));
        if (Text.size() < Suffix.size())
            return false;
        const std::size_t Offset = Text.size() - Suffix.size();
        for (std::size_t Index = 0; Index < Suffix.size(); ++Index)
        {
            unsigned char A = static_cast<unsigned char>(Text[Offset + Index]);
            unsigned char B = static_cast<unsigned char>(Suffix[Index]);
            if (A >= 'A' && A <= 'Z')
                A = static_cast<unsigned char>(A - 'A' + 'a');
            if (B >= 'A' && B <= 'Z')
                B = static_cast<unsigned char>(B - 'A' + 'a');
            if (A != B)
                return false;
        }
        return true;
    }
}

struct FContentStore::FImpl
{
    struct FPackagedEntry
    {
        int32_t ArchiveIndex = -1;
        int32_t EntryIndex = -1;
    };

    EContentMode Mode = EContentMode::Uninitialized;
    bool bInitialized = false;
    FString ContentRoot;
    FString ManifestPath;
    FContentManifestData Manifest;
    std::vector<std::unique_ptr<FContentArchive>> Archives;
    std::vector<const FContentArchiveEntryInfo*> Entries;
    TMap<FString, FPackagedEntry> PackagedEntries;

    void Reset()
    {
        Mode = EContentMode::Uninitialized;
        bInitialized = false;
        ContentRoot.Empty();
        ManifestPath.Empty();
        Manifest = FContentManifestData();
        Archives.clear();
        Entries.clear();
        PackagedEntries.Empty();
    }

    bool ResolveDevelopmentFile(
        const FString& VirtualPath,
        FString& OutAbsolutePath,
        FString* OutError) const
    {
        if (!bInitialized || Mode != EContentMode::Development)
            return SetError(OutError, "The content store is not initialized in Development mode.");
        FString Relative;
        if (!NormalizeVirtualPath(VirtualPath, Relative, OutError))
            return false;
        FString FullPath = BuildFilesystemPath(ContentRoot, Relative);
        if (!FFileSystem::ValidatePathWithinDirectory(ContentRoot, FullPath, OutError))
            return false;
        OutAbsolutePath = eastl::move(FullPath);
        return true;
    }

    const FPackagedEntry* FindPackagedEntry(
        const FString& VirtualPath,
        FString& OutRelative,
        FString* OutError) const
    {
        if (!NormalizeVirtualPath(VirtualPath, OutRelative, OutError))
            return nullptr;
        const FPackagedEntry* Entry = PackagedEntries.Find(OutRelative);
        if (!Entry)
            SetError(OutError, "The requested file is not present in packaged content.");
        return Entry;
    }

    const FContentArchiveEntryInfo* GetPackagedEntryInfo(
        const FPackagedEntry& Entry) const
    {
        if (Entry.ArchiveIndex < 0
            || static_cast<std::size_t>(Entry.ArchiveIndex) >= Archives.size())
            return nullptr;
        const TArray<FContentArchiveEntryInfo>& ArchiveEntries =
            Archives[static_cast<std::size_t>(Entry.ArchiveIndex)]->GetEntries();
        if (Entry.EntryIndex < 0 || Entry.EntryIndex >= ArchiveEntries.Num())
            return nullptr;
        return &ArchiveEntries[Entry.EntryIndex];
    }
};

FContentStore& FContentStore::Get()
{
    static FContentStore* Instance = new FContentStore();
    return *Instance;
}

const char* FContentStore::ClassifyContentType(const FString& VirtualPath)
{
    const std::string_view Path(VirtualPath.CStr(), static_cast<std::size_t>(VirtualPath.Len()));
    if (Path.size() > 8 && Path.substr(0, 8) == "Shaders/")
        return "Shader";
    const auto EndsWith = [Path](std::string_view Suffix)
    {
        return Path.size() >= Suffix.size()
            && Path.substr(Path.size() - Suffix.size()) == Suffix;
    };
    if (EndsWith(".tasset"))
        return "Asset";
    if (EndsWith(".tmap"))
        return "Map";
    return "Data";
}

FContentStore::FContentStore()
    : Impl(new FImpl())
{
}

FContentStore::~FContentStore()
{
    Shutdown();
    delete Impl;
    Impl = nullptr;
}

bool FContentStore::Initialize(const FString& InContentRoot, FString* OutError)
{
    ClearError(OutError);
    Impl->Reset();
    if (InContentRoot.IsEmpty())
        return SetError(OutError, "The content root path is empty.");

    bool bExists = false;
    if (!FFileSystem::Exists(InContentRoot, bExists, OutError))
        return SetError(OutError, "Could not inspect the project content directory.");
    if (!bExists)
        return SetError(OutError, "The project content directory does not exist.");
    if (!FFileSystem::IsDirectory(InContentRoot))
        return SetError(OutError, "The project content root is not a directory.");

    FString CanonicalRoot;
    if (!FFileSystem::GetCanonicalPath(InContentRoot, CanonicalRoot, OutError))
        return SetError(OutError, "Could not normalize the project content directory.");

    const FString ManifestPath = FPaths::Combine(
        CanonicalRoot, FString(ContentManifestFileName));
    const bool bHasManifest = FFileSystem::IsRegularFile(ManifestPath);

    if (bHasManifest)
    {
        const FString DescriptorPath = FPaths::Combine(
            CanonicalRoot, FString(ContentPackageDescriptorFileName));
        if (!FFileSystem::IsRegularFile(DescriptorPath))
        {
            Impl->Reset();
            return SetError(OutError,
                "Packaged content is missing its .tpackage descriptor.");
        }

        FContentManifestData Manifest;
        if (!FContentManifest::LoadFromFile(ManifestPath, Manifest, OutError))
        {
            Impl->Reset();
            return false;
        }

        std::vector<std::unique_ptr<FContentArchive>> Archives;
        Archives.reserve(Manifest.Archives.Num());

        TMap<FString, FImpl::FPackagedEntry> PackagedEntries;
        std::vector<const FContentArchiveEntryInfo*> Entries;
        for (int32_t ArchiveIndex = 0; ArchiveIndex < Manifest.Archives.Num(); ++ArchiveIndex)
        {
            const FContentManifestArchive& ArchiveInfo = Manifest.Archives[ArchiveIndex];
            const FString ArchivePath = FPaths::Combine(
                CanonicalRoot, ArchiveInfo.Name);
            auto Archive = std::make_unique<FContentArchive>();
            if (!Archive->Open(ArchivePath, OutError))
            {
                Impl->Reset();
                return SetError(OutError, "Could not open a packaged content archive.");
            }
            const TArray<FContentArchiveEntryInfo>& ArchiveEntries = Archive->GetEntries();
            if (ArchiveEntries.Num() != ArchiveInfo.EntryCount)
            {
                Impl->Reset();
                return SetError(OutError, "A packaged content archive does not match its manifest entry count.");
            }
            for (int32_t EntryIndex = 0; EntryIndex < ArchiveEntries.Num(); ++EntryIndex)
            {
                const FContentArchiveEntryInfo& Entry = ArchiveEntries[EntryIndex];
                if (PackagedEntries.Contains(Entry.Path))
                {
                    Impl->Reset();
                    return SetError(OutError, "Packaged content contains duplicate file paths across archives.");
                }
                if (Entry.Type != ArchiveInfo.Type)
                {
                    Impl->Reset();
                    return SetError(OutError, "A packaged content entry's type does not match its archive manifest.");
                }
                PackagedEntries.Add(
                    Entry.Path, FImpl::FPackagedEntry{ ArchiveIndex, EntryIndex });
                Entries.push_back(&Entry);
            }
            Archives.push_back(eastl::move(Archive));
        }

        Impl->Mode = EContentMode::Packaged;
        Impl->bInitialized = true;
        Impl->ContentRoot = CanonicalRoot;
        Impl->ManifestPath = ManifestPath;
        Impl->Manifest = eastl::move(Manifest);
        Impl->Archives = eastl::move(Archives);
        Impl->Entries = eastl::move(Entries);
        Impl->PackagedEntries = eastl::move(PackagedEntries);
        return true;
    }

    Impl->Mode = EContentMode::Development;
    Impl->bInitialized = true;
    Impl->ContentRoot = CanonicalRoot;
    Impl->ManifestPath = ManifestPath;
    return true;
}

void FContentStore::Shutdown()
{
    if (Impl)
        Impl->Reset();
}

bool FContentStore::IsInitialized() const
{
    return Impl && Impl->bInitialized;
}

EContentMode FContentStore::GetMode() const
{
    return Impl ? Impl->Mode : EContentMode::Uninitialized;
}

bool FContentStore::IsPackaged() const
{
    return IsInitialized() && Impl->Mode == EContentMode::Packaged;
}

bool FContentStore::IsDevelopment() const
{
    return IsInitialized() && Impl->Mode == EContentMode::Development;
}

const FString& FContentStore::GetContentRoot() const
{
    static const FString Empty;
    return Impl ? Impl->ContentRoot : Empty;
}

const FString& FContentStore::GetManifestPath() const
{
    static const FString Empty;
    return Impl ? Impl->ManifestPath : Empty;
}

bool FContentStore::Exists(const FString& VirtualPath, bool& OutExists) const
{
    OutExists = false;
    if (!IsInitialized())
        return false;
    if (Impl->Mode == EContentMode::Packaged)
    {
        FString Relative;
        if (!NormalizeVirtualPath(VirtualPath, Relative, nullptr))
            return false;
        OutExists = Impl->PackagedEntries.Contains(Relative);
        return true;
    }
    FString Absolute;
    if (!Impl->ResolveDevelopmentFile(VirtualPath, Absolute, nullptr))
        return false;
    OutExists = FFileSystem::IsRegularFile(Absolute);
    return true;
}

bool FContentStore::GetFileInfo(const FString& VirtualPath, FContentFileInfo& OutInfo) const
{
    OutInfo = FContentFileInfo();
    if (!IsInitialized())
        return false;
    if (Impl->Mode == EContentMode::Packaged)
    {
        FString Relative;
        if (!NormalizeVirtualPath(VirtualPath, Relative, nullptr))
            return false;
        const FImpl::FPackagedEntry* Entry = Impl->PackagedEntries.Find(Relative);
        const FContentArchiveEntryInfo* Info = Entry ? Impl->GetPackagedEntryInfo(*Entry) : nullptr;
        if (!Info)
            return false;
        OutInfo.Path = Info->Path;
        OutInfo.Type = Info->Type;
        OutInfo.PersistentID = Info->PersistentID;
        OutInfo.Size = Info->UncompressedSize;
        return true;
    }
    FString Absolute;
    if (!Impl->ResolveDevelopmentFile(VirtualPath, Absolute, nullptr))
        return false;
    if (!FFileSystem::IsRegularFile(Absolute))
        return false;
    uint64_t Size = 0;
    if (!FFileSystem::GetFileSize(Absolute, Size))
        return false;
    FString Relative;
    if (!NormalizeVirtualPath(VirtualPath, Relative, nullptr))
        return false;
    OutInfo.Path = Relative;
    OutInfo.Type = ClassifyContentType(Relative);
    OutInfo.Size = Size;
    return true;
}

bool FContentStore::GetFileSize(const FString& VirtualPath, uint64_t& OutSize) const
{
    OutSize = 0;
    FContentFileInfo Info;
    if (!GetFileInfo(VirtualPath, Info))
        return false;
    OutSize = Info.Size;
    return true;
}

bool FContentStore::ReadFile(
    const FString& VirtualPath,
    TArray<uint8_t>& OutBytes,
    uint64_t MaximumBytes,
    FString* OutError) const
{
    ClearError(OutError);
    OutBytes.Empty();
    if (!IsInitialized())
        return SetError(OutError, "The content store is not initialized.");
    if (Impl->Mode == EContentMode::Packaged)
    {
        FString Relative;
        const FImpl::FPackagedEntry* Entry = Impl->FindPackagedEntry(VirtualPath, Relative, OutError);
        if (!Entry)
            return false;
        const int32_t ArchiveIndex = Entry->ArchiveIndex;
        if (ArchiveIndex < 0 || static_cast<std::size_t>(ArchiveIndex) >= Impl->Archives.size())
            return SetError(OutError, "The packaged content archive is unavailable.");
        return Impl->Archives[static_cast<std::size_t>(ArchiveIndex)]->ReadEntry(
            Relative, OutBytes, MaximumBytes, OutError);
    }

    FString Absolute;
    if (!Impl->ResolveDevelopmentFile(VirtualPath, Absolute, OutError))
        return false;
    if (!FFileSystem::IsRegularFile(Absolute))
        return SetError(OutError, "The requested content file does not exist.");
    return FFileSystem::ReadFile(Absolute, OutBytes, MaximumBytes, OutError);
}

bool FContentStore::ReadFilePrefix(
    const FString& VirtualPath,
    TArray<uint8_t>& OutBytes,
    uint64_t MaximumBytes,
    FString* OutError) const
{
    ClearError(OutError);
    OutBytes.Empty();
    if (!IsInitialized())
        return SetError(OutError, "The content store is not initialized.");
    if (Impl->Mode == EContentMode::Packaged)
    {
        FString Relative;
        const FImpl::FPackagedEntry* Entry = Impl->FindPackagedEntry(VirtualPath, Relative, OutError);
        if (!Entry)
            return false;
        const int32_t ArchiveIndex = Entry->ArchiveIndex;
        if (ArchiveIndex < 0 || static_cast<std::size_t>(ArchiveIndex) >= Impl->Archives.size())
            return SetError(OutError, "The packaged content archive is unavailable.");
        return Impl->Archives[static_cast<std::size_t>(ArchiveIndex)]->ReadEntryPrefix(
            Relative, OutBytes, MaximumBytes, OutError);
    }

    FString Absolute;
    if (!Impl->ResolveDevelopmentFile(VirtualPath, Absolute, OutError))
        return false;
    if (!FFileSystem::IsRegularFile(Absolute))
        return SetError(OutError, "The requested content file does not exist.");
    return FFileSystem::ReadFilePrefix(Absolute, OutBytes, MaximumBytes, OutError);
}

bool FContentStore::ReadFileRange(
    const FString& VirtualPath,
    uint64_t Offset,
    uint64_t RequestedBytes,
    TArray<uint8_t>& OutBytes,
    FString* OutError) const
{
    ClearError(OutError);
    OutBytes.Empty();
    if (!IsInitialized())
        return SetError(OutError, "The content store is not initialized.");
    if (Impl->Mode == EContentMode::Packaged)
    {
        FString Relative;
        const FImpl::FPackagedEntry* Entry = Impl->FindPackagedEntry(VirtualPath, Relative, OutError);
        if (!Entry)
            return false;
        const int32_t ArchiveIndex = Entry->ArchiveIndex;
        if (ArchiveIndex < 0 || static_cast<std::size_t>(ArchiveIndex) >= Impl->Archives.size())
            return SetError(OutError, "The packaged content archive is unavailable.");
        return Impl->Archives[static_cast<std::size_t>(ArchiveIndex)]->ReadEntryRange(
            Relative, Offset, RequestedBytes, OutBytes, OutError);
    }

    FString Absolute;
    if (!Impl->ResolveDevelopmentFile(VirtualPath, Absolute, OutError))
        return false;
    if (!FFileSystem::IsRegularFile(Absolute))
        return SetError(OutError, "The requested content file does not exist.");
    return FFileSystem::ReadFileRange(
        Absolute, Offset, RequestedBytes, OutBytes, OutError);
}

bool FContentStore::Enumerate(
    TArray<FString>& OutPaths,
    const FString& Extension,
    const FString& Type,
    FString* OutError) const
{
    ClearError(OutError);
    OutPaths.Empty();
    if (!IsInitialized())
        return SetError(OutError, "The content store is not initialized.");

    if (Impl->Mode == EContentMode::Packaged)
    {
        for (const FContentArchiveEntryInfo* Entry : Impl->Entries)
        {
            if (!Entry)
                continue;
            if (!Type.IsEmpty() && Entry->Type != Type)
                continue;
            if (!EndsWithExtension(Entry->Path, Extension))
                continue;
            OutPaths.Add(Entry->Path);
        }
        std::sort(OutPaths.begin(), OutPaths.end(),
            [](const FString& A, const FString& B)
            {
                return A.GetInternal() < B.GetInternal();
            });
        return true;
    }

    TArray<FString> Found;
    if (!FFileSystem::EnumerateFilesRecursively(
            Impl->ContentRoot, Extension, Found, OutError))
        return SetError(OutError, "Could not enumerate the development content directory.");
    for (const FString& Path : Found)
    {
        if (!Type.IsEmpty() && FString(ClassifyContentType(Path)) != Type)
            continue;
        OutPaths.Add(Path);
    }
    std::sort(OutPaths.begin(), OutPaths.end(),
        [](const FString& A, const FString& B)
        {
            return A.GetInternal() < B.GetInternal();
        });
    return true;
}

bool FContentStore::WriteFile(
    const FString& VirtualPath,
    const TArray<uint8_t>& Bytes,
    FString* OutError)
{
    ClearError(OutError);
    if (!IsInitialized())
        return SetError(OutError, "The content store is not initialized.");
    if (Impl->Mode == EContentMode::Packaged)
        return SetError(OutError, "Packaged content is immutable and cannot be modified.");
    FString Absolute;
    if (!Impl->ResolveDevelopmentFile(VirtualPath, Absolute, OutError))
        return false;
    if (!FFileSystem::WriteFileAtomically(Absolute, Bytes, OutError))
        return SetError(OutError, "Could not write the content file.");
    return true;
}

bool FContentStore::DeleteFile(const FString& VirtualPath, FString* OutError)
{
    ClearError(OutError);
    if (!IsInitialized())
        return SetError(OutError, "The content store is not initialized.");
    if (Impl->Mode == EContentMode::Packaged)
        return SetError(OutError, "Packaged content is immutable and cannot be modified.");
    FString Absolute;
    if (!Impl->ResolveDevelopmentFile(VirtualPath, Absolute, OutError))
        return false;
    return FFileSystem::RemoveFile(Absolute, OutError);
}
