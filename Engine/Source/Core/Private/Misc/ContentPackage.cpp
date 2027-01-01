#include "Misc/ContentPackage.h"

#include "Misc/ContentArchive.h"
#include "Misc/ContentCodec.h"
#include "Misc/ContentStore.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    constexpr uint32_t PackageTag = 0x4B505454u; // "TTPK"
    constexpr uint32_t AssetTag = 0x54535341u;   // "ASST"
    constexpr uint32_t WorldPackageTag = 0x50414D54u; // "TMAP"
    constexpr uint32_t ObjectGraphTag = 0x46524754u; // "TGRF"
    constexpr uint32_t ObjectRecordTag = 0x4A424F54u; // "TBOT"
    constexpr uint64_t MaximumAssetEnvelopeBytes = 1024ull * 1024ull;

    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Content packaging failed.");
        return false;
    }

    void ClearError(FString* OutError)
    {
        if (OutError)
            OutError->Empty();
    }

    bool IsSafeRelativePath(const FString& Path)
    {
        if (Path.IsEmpty() || Path.Len() > 1024)
            return false;
        const std::string_view Text(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        if (Text.front() == '/' || Text.back() == '/')
            return false;
        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Text.size(); ++Index)
        {
            if (Index != Text.size() && Text[Index] != '/')
                continue;
            const std::string_view Segment = Text.substr(SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return false;
            for (const unsigned char Character : Segment)
            {
                if (Character < 0x20u || Character == '\\' || Character == ':' ||
                    Character == '?' || Character == '*' || Character == '"' ||
                    Character == '<' || Character == '>' || Character == '|')
                    return false;
            }
            SegmentStart = Index + 1;
        }
        return true;
    }

    bool IsValidPackagePath(const FString& PackagePath)
    {
        if (PackagePath.Len() < 2 || PackagePath.Len() > 256)
            return false;
        const std::string_view Text(PackagePath.CStr(), static_cast<std::size_t>(PackagePath.Len()));
        if (Text.front() != '/' || Text.back() == '/')
            return false;
        std::size_t SegmentStart = 1;
        for (std::size_t Index = 1; Index <= Text.size(); ++Index)
        {
            if (Index != Text.size() && Text[Index] != '/')
                continue;
            const std::string_view Segment = Text.substr(SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return false;
            SegmentStart = Index + 1;
        }
        return true;
    }

    bool ReadU32(const uint8_t* Data, std::size_t Size, std::size_t& Position, uint32_t& OutValue)
    {
        if (Position > Size || Size - Position < 4)
            return false;
        OutValue = static_cast<uint32_t>(Data[Position])
            | (static_cast<uint32_t>(Data[Position + 1]) << 8)
            | (static_cast<uint32_t>(Data[Position + 2]) << 16)
            | (static_cast<uint32_t>(Data[Position + 3]) << 24);
        Position += 4;
        return true;
    }

    void WriteU32(std::vector<uint8_t>& Out, uint32_t Value)
    {
        for (int Shift = 0; Shift < 32; Shift += 8)
            Out.push_back(static_cast<uint8_t>((Value >> Shift) & 0xFFu));
    }

    bool ReadString(
        const uint8_t* Data,
        std::size_t Size,
        std::size_t& Position,
        std::string& OutValue,
        std::size_t MaximumLength = 64ull * 1024ull)
    {
        uint32_t Length = 0;
        if (!ReadU32(Data, Size, Position, Length))
            return false;
        if (Length > MaximumLength || Length > Size - Position)
            return false;
        OutValue.assign(
            reinterpret_cast<const char*>(Data + Position),
            static_cast<std::size_t>(Length));
        Position += Length;
        return true;
    }

    void WriteString(std::vector<uint8_t>& Out, const std::string& Value)
    {
        WriteU32(Out, static_cast<uint32_t>(Value.size()));
        Out.insert(Out.end(),
            reinterpret_cast<const uint8_t*>(Value.data()),
            reinterpret_cast<const uint8_t*>(Value.data()) + Value.size());
    }

    bool ParsePackageDescriptor(
        const TArray<uint8_t>& Bytes,
        const FString& ExpectedPackagePath,
        FString& OutPersistentID)
    {
        OutPersistentID.Empty();
        const std::size_t Size = static_cast<std::size_t>(Bytes.Num());
        if (Size == 0 || Size > 64ull * 1024ull)
            return false;
        const uint8_t* Data = Bytes.GetData();
        std::size_t Position = 0;
        uint32_t Tag = 0;
        std::string StoredPath;
        std::string PersistentID;
        if (!ReadU32(Data, Size, Position, Tag)
            || Tag != PackageTag
            || !ReadString(Data, Size, Position, StoredPath)
            || !ReadString(Data, Size, Position, PersistentID)
            || Position != Size)
            return false;
        if (StoredPath != ExpectedPackagePath.CStr() || PersistentID.empty()
            || PersistentID.size() > 128)
            return false;
        OutPersistentID = FString(PersistentID.c_str());
        return true;
    }

    bool ReadPackageDescriptorFile(
        const FString& Path,
        const FString& ExpectedPackagePath,
        FString& OutPersistentID,
        bool& bOutPresent,
        FString* OutError)
    {
        bOutPresent = false;
        OutPersistentID.Empty();
        if (!FFileSystem::IsRegularFile(Path))
            return true;
        bOutPresent = true;
        uint64_t FileSize = 0;
        TArray<uint8_t> Bytes;
        if (!FFileSystem::GetFileSize(Path, FileSize, OutError)
            || FileSize == 0 || FileSize > 64ull * 1024ull
            || !FFileSystem::ReadFile(Path, Bytes, 64ull * 1024ull, OutError)
            || !ParsePackageDescriptor(Bytes, ExpectedPackagePath, OutPersistentID))
            return SetError(OutError, "The existing .tpackage descriptor is invalid or does not match the content package path.");
        return true;
    }

    FString GeneratePersistentID(const FString& ProjectName, const FString& PackagePath)
    {
        const std::string Seed = std::string("telos.content.package:")
            + PackagePath.CStr() + ":" + ProjectName.CStr();
        const std::string Seed2 = std::string("telos.content.package.id:")
            + ProjectName.CStr() + ":" + PackagePath.CStr();
        const uint64_t A = TelosContentCodec::Fnv1a64(Seed.data(), Seed.size());
        const uint64_t B = TelosContentCodec::Fnv1a64(Seed2.data(), Seed2.size());
        char Buffer[33]{};
        std::snprintf(Buffer, sizeof(Buffer), "%016llx%016llx",
            static_cast<unsigned long long>(A),
            static_cast<unsigned long long>(B));
        return FString(Buffer);
    }

    std::vector<uint8_t> BuildPackageDescriptor(
        const FString& PackagePath,
        const FString& PersistentID)
    {
        std::vector<uint8_t> Bytes;
        WriteU32(Bytes, PackageTag);
        WriteString(Bytes, std::string(PackagePath.CStr()));
        WriteString(Bytes, std::string(PersistentID.CStr()));
        return Bytes;
    }

    bool ExtractObjectEnvelope(
        const TArray<uint8_t>& Bytes,
        uint32_t ExpectedFileTag,
        const FString& ExpectedStoredPath,
        FString& OutPersistentID)
    {
        OutPersistentID.Empty();
        const std::size_t Size = static_cast<std::size_t>(Bytes.Num());
        const uint8_t* Data = Bytes.GetData();
        std::size_t Position = 0;
        uint32_t Tag = 0;
        std::string StoredPath;
        std::string ClassPath;
        if (!ReadU32(Data, Size, Position, Tag) || Tag != ExpectedFileTag
            || !ReadString(Data, Size, Position, StoredPath)
            || !ReadString(Data, Size, Position, ClassPath)
            || StoredPath != ExpectedStoredPath.CStr() || ClassPath.empty())
            return false;

        uint32_t GraphTag = 0;
        uint32_t ObjectCount = 0;
        uint32_t RecordTag = 0;
        std::string RecordClass;
        std::string PersistentID;
        if (!ReadU32(Data, Size, Position, GraphTag) || GraphTag != ObjectGraphTag
            || !ReadU32(Data, Size, Position, ObjectCount) || ObjectCount == 0
            || !ReadU32(Data, Size, Position, RecordTag) || RecordTag != ObjectRecordTag
            || !ReadString(Data, Size, Position, RecordClass) || RecordClass.empty()
            || !ReadString(Data, Size, Position, PersistentID) || PersistentID.empty())
            return false;

        OutPersistentID = FString(PersistentID.c_str());
        return true;
    }

    bool ReadJsonStringField(
        const std::string& Object,
        const char* FieldName,
        std::string& OutValue)
    {
        const std::string Key = std::string("\"") + FieldName + "\"";
        const std::size_t KeyPosition = Object.find(Key);
        if (KeyPosition == std::string::npos)
            return false;
        std::size_t Position = Object.find(':', KeyPosition + Key.size());
        if (Position == std::string::npos)
            return false;
        ++Position;
        while (Position < Object.size()
            && (Object[Position] == ' ' || Object[Position] == '\t'
                || Object[Position] == '\r' || Object[Position] == '\n'))
            ++Position;
        if (Position >= Object.size() || Object[Position++] != '"')
            return false;
        OutValue.clear();
        while (Position < Object.size())
        {
            char Character = Object[Position++];
            if (Character == '"')
                return true;
            if (Character != '\\')
            {
                if (static_cast<unsigned char>(Character) < 0x20u)
                    return false;
                OutValue.push_back(Character);
                continue;
            }
            if (Position >= Object.size())
                return false;
            Character = Object[Position++];
            switch (Character)
            {
            case '"': OutValue.push_back('"'); break;
            case '\\': OutValue.push_back('\\'); break;
            case '/': OutValue.push_back('/'); break;
            case 'b': OutValue.push_back('\b'); break;
            case 'f': OutValue.push_back('\f'); break;
            case 'n': OutValue.push_back('\n'); break;
            case 'r': OutValue.push_back('\r'); break;
            case 't': OutValue.push_back('\t'); break;
            default: return false;
            }
        }
        return false;
    }

    bool ValidateShaderCatalog(
        const std::string& Json,
        const std::set<std::string>& StagedShaderFiles,
        int32_t& OutRecordCount,
        FString* OutError)
    {
        OutRecordCount = 0;
        const std::size_t VersionKey = Json.find("\"schemaVersion\"");
        if (VersionKey == std::string::npos)
            return SetError(OutError, "The cooked shader catalog is missing its schema version.");
        const std::size_t VersionColon = Json.find(':', VersionKey);
        if (VersionColon == std::string::npos)
            return SetError(OutError, "The cooked shader catalog has a malformed schema version.");
        std::size_t VersionPosition = VersionColon + 1;
        while (VersionPosition < Json.size()
            && (Json[VersionPosition] == ' ' || Json[VersionPosition] == '\t'))
            ++VersionPosition;
        if (VersionPosition >= Json.size() || Json[VersionPosition] != '1')
            return SetError(OutError, "The cooked shader catalog has an unsupported schema version.");

        const std::size_t ShaderArrayKey = Json.find("\"shaders\"");
        if (ShaderArrayKey == std::string::npos)
            return SetError(OutError, "The cooked shader catalog is missing its shaders array.");
        const std::size_t ArrayStart = Json.find('[', ShaderArrayKey);
        if (ArrayStart == std::string::npos)
            return SetError(OutError, "The cooked shader catalog shaders array is malformed.");

        bool bInsideString = false;
        bool bEscaped = false;
        int32_t ObjectDepth = 0;
        std::size_t ObjectStart = std::string::npos;
        bool bClosed = false;
        for (std::size_t Index = ArrayStart + 1; Index < Json.size(); ++Index)
        {
            const char Character = Json[Index];
            if (bInsideString)
            {
                if (bEscaped)
                    bEscaped = false;
                else if (Character == '\\')
                    bEscaped = true;
                else if (Character == '"')
                    bInsideString = false;
                continue;
            }
            if (Character == '"')
            {
                bInsideString = true;
                continue;
            }
            if (Character == '{')
            {
                if (ObjectDepth++ == 0)
                    ObjectStart = Index;
                continue;
            }
            if (Character == '}')
            {
                if (ObjectDepth <= 0)
                    return SetError(OutError, "The cooked shader catalog is malformed.");
                if (--ObjectDepth == 0 && ObjectStart != std::string::npos)
                {
                    const std::string Object = Json.substr(ObjectStart, Index - ObjectStart + 1);
                    std::string Source;
                    std::string EntryPoint;
                    std::string Stage;
                    std::string Backend;
                    std::string Target;
                    std::string Binary;
                    std::string Reflection;
                    if (!ReadJsonStringField(Object, "source", Source)
                        || !ReadJsonStringField(Object, "entryPoint", EntryPoint)
                        || !ReadJsonStringField(Object, "stage", Stage)
                        || !ReadJsonStringField(Object, "backend", Backend)
                        || !ReadJsonStringField(Object, "target", Target)
                        || !ReadJsonStringField(Object, "binary", Binary)
                        || !ReadJsonStringField(Object, "reflection", Reflection))
                        return SetError(OutError, "The cooked shader catalog contains an incomplete record.");
                    const auto IsSafeStagedPath = [](const std::string& Value)
                    {
                        if (Value.empty() || Value.front() == '/' || Value.back() == '/')
                            return false;
                        std::size_t SegmentStart = 0;
                        for (std::size_t Position = 0; Position <= Value.size(); ++Position)
                        {
                            if (Position != Value.size() && Value[Position] != '/')
                                continue;
                            const std::string_view Segment(Value.data() + SegmentStart, Position - SegmentStart);
                            if (Segment.empty() || Segment == "." || Segment == "..")
                                return false;
                            for (const unsigned char Ch : Segment)
                                if (Ch < 0x20u || Ch == ':')
                                    return false;
                            SegmentStart = Position + 1;
                        }
                        return true;
                    };
                    if (!IsSafeStagedPath(Binary) || !IsSafeStagedPath(Reflection)
                        || !StagedShaderFiles.contains(Binary)
                        || !StagedShaderFiles.contains(Reflection))
                        return SetError(OutError, "The cooked shader catalog references a missing binary or reflection artifact.");
                    ++OutRecordCount;
                    ObjectStart = std::string::npos;
                }
                continue;
            }
            if (Character == ']' && ObjectDepth == 0)
            {
                bClosed = true;
                break;
            }
        }
        if (!bClosed)
            return SetError(OutError, "The cooked shader catalog shaders array is unterminated.");
        return true;
    }

    FString NormalizePath(const FString& Path)
    {
        std::string Text(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        for (char& Character : Text)
            if (Character == '\\')
                Character = '/';
        return FString(Text.c_str());
    }

    bool IsHiddenOrPackagingArtifact(const FString& Path)
    {
        const std::string_view Text(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        const std::size_t Slash = Text.find_last_of('/');
        const std::string_view FileName = Slash == std::string_view::npos
            ? Text : Text.substr(Slash + 1);
        if (FileName.empty() || FileName.front() == '.')
            return true;
        return false;
    }

    bool EndsWith(const FString& Path, const char* Suffix)
    {
        const std::string_view Text(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        const std::string_view End(Suffix);
        return Text.size() >= End.size()
            && Text.substr(Text.size() - End.size()) == End;
    }
}

bool FContentPackageBuilder::Build(
    const FString& SourceContentDirectory,
    const FString& CookedShaderDirectory,
    const FString& OutputDirectory,
    const FString& ProjectName,
    const FString& PackagePath,
    FContentPackageResult* OutResult,
    FString* OutError)
{
    ClearError(OutError);
    if (OutResult)
        *OutResult = FContentPackageResult();

    if (OutputDirectory.IsEmpty())
        return SetError(OutError, "The package output directory is empty.");
    if (!IsValidPackagePath(PackagePath))
        return SetError(OutError, "The package virtual path is invalid.");

    FString OutputContentDirectory = FPaths::Combine(
        OutputDirectory, FString("Content"));
    if (!FFileSystem::IsDirectory(OutputDirectory))
    {
        if (!FFileSystem::CreateDirectoryTree(OutputDirectory, OutError))
            return SetError(OutError, "Could not create the package output directory.");
    }

    if (!SourceContentDirectory.IsEmpty() && FFileSystem::IsDirectory(SourceContentDirectory))
    {
        FString CanonicalSource;
        FString CanonicalOutput;
        if (FFileSystem::GetCanonicalPath(SourceContentDirectory, CanonicalSource, OutError)
            && FFileSystem::GetCanonicalPath(OutputContentDirectory, CanonicalOutput, OutError))
        {
            if (CanonicalSource == CanonicalOutput)
                return SetError(OutError, "The packaged content output directory must not be the source content directory.");
        }
    }

    // Preserve the package's persistent identity from authoritative source
    // content, else from an existing staged package, else emit a stable one.
    FString PersistentID;
    const FString OutputDescriptorPath = FPaths::Combine(
        OutputContentDirectory, FString(ContentPackageDescriptorFileName));
    const FString SourceDescriptor = SourceContentDirectory.IsEmpty()
        ? FString()
        : FPaths::Combine(SourceContentDirectory, FString(ContentPackageDescriptorFileName));
    if (SourceContentDirectory.IsEmpty() || !FFileSystem::IsDirectory(SourceContentDirectory))
    {
        // No loose source content directory; only an existing output descriptor may exist.
    }
    else if (FFileSystem::IsRegularFile(SourceDescriptor))
    {
        FString SourceID;
        bool bPresent = false;
        if (!ReadPackageDescriptorFile(
                SourceDescriptor, PackagePath, SourceID, bPresent, OutError))
            return false;
        if (bPresent)
            PersistentID = SourceID;
    }
    if (PersistentID.IsEmpty() && FFileSystem::IsRegularFile(OutputDescriptorPath))
    {
        // The staged descriptor is a generated build artifact. If it is stale or
        // from an older descriptor format, fall back to a deterministic identity
        // instead of failing the packaging step.
        FString OutputID;
        bool bPresent = false;
        FString IgnoredError;
        if (ReadPackageDescriptorFile(
                OutputDescriptorPath, PackagePath, OutputID, bPresent, &IgnoredError)
            && bPresent)
            PersistentID = OutputID;
    }
    if (PersistentID.IsEmpty())
        PersistentID = GeneratePersistentID(ProjectName, PackagePath);

    if (FFileSystem::IsDirectory(OutputContentDirectory))
    {
        if (!FFileSystem::RemoveDirectoryTree(OutputContentDirectory, OutError))
            return SetError(OutError, "Could not clean the packaged content directory.");
    }
    if (!FFileSystem::CreateDirectoryTree(OutputContentDirectory, OutError))
        return SetError(OutError, "Could not create the packaged content directory.");

    struct FPendingEntry
    {
        FString VirtualPath;
        FString Type;
        FString PersistentID;
        FString SourceFile;
    };
    std::vector<FPendingEntry> PendingEntries;
    std::set<std::string> PendingPaths;

    bool bHasShaderSources = false;
    if (!SourceContentDirectory.IsEmpty()
        && FFileSystem::IsDirectory(SourceContentDirectory))
    {
        TArray<FString> LooseFiles;
        if (!FFileSystem::EnumerateFilesRecursively(
                SourceContentDirectory, FString(), LooseFiles, OutError))
            return SetError(OutError, "Could not enumerate the project's loose content directory.");

        for (const FString& RawRelative : LooseFiles)
        {
            const FString Relative = NormalizePath(RawRelative);
            const std::string_view RelativeText(
                Relative.CStr(), static_cast<std::size_t>(Relative.Len()));
            if (EndsWith(Relative, ".slang")
                && RelativeText.substr(0, 8) == "Shaders/")
                bHasShaderSources = true;

            if (IsHiddenOrPackagingArtifact(Relative)
                || Relative == ContentManifestFileName
                || Relative == ContentPackageDescriptorFileName
                || EndsWith(Relative, ".tpak")
                || EndsWith(Relative, ".slang")
                || RelativeText.substr(0, 8) == "Shaders/")
                continue;
            if (!IsSafeRelativePath(Relative))
                return SetError(OutError, "A loose content file has an invalid relative path.");

            const FString SourceFile = FPaths::Combine(
                SourceContentDirectory, RawRelative);
            FPendingEntry Entry;
            Entry.VirtualPath = Relative;
            Entry.Type = FString(FContentStore::ClassifyContentType(Relative));
            Entry.SourceFile = SourceFile;

            if (EndsWith(Relative, ".tasset") || EndsWith(Relative, ".tmap"))
            {
                const bool bIsMap = EndsWith(Relative, ".tmap");
                const std::string Extension = bIsMap ? ".tmap" : ".tasset";
                std::string ExpectedStoredPath = std::string(PackagePath.CStr()) + "/";
                ExpectedStoredPath.append(
                    Relative.CStr(), static_cast<std::size_t>(Relative.Len()) - Extension.size());

                TArray<uint8_t> HeaderBytes;
                if (!FFileSystem::ReadFilePrefix(
                        SourceFile, HeaderBytes, MaximumAssetEnvelopeBytes, OutError))
                    return SetError(OutError, "Could not read a project content file header.");
                FString EntryPersistentID;
                if (!ExtractObjectEnvelope(
                        HeaderBytes,
                        bIsMap ? WorldPackageTag : AssetTag,
                        FString(ExpectedStoredPath.c_str()),
                        EntryPersistentID))
                    return SetError(OutError, "A project .tasset or .tmap file has an invalid or mismatched header.");
                Entry.PersistentID = EntryPersistentID;
            }

            if (!PendingPaths.insert(std::string(Relative.CStr())).second)
                return SetError(OutError, "Packaged content contains duplicate virtual file paths.");
            PendingEntries.push_back(std::move(Entry));
        }
    }

    const FString CatalogVirtualPath = "Shaders/ShaderCatalog.json";
    const bool bHasCookedShaderDirectory =
        !CookedShaderDirectory.IsEmpty() && FFileSystem::IsDirectory(CookedShaderDirectory);
    if (bHasShaderSources && !bHasCookedShaderDirectory)
        return SetError(OutError, "The project has Slang shader sources but no cooked shader output was provided.");

    if (bHasCookedShaderDirectory)
    {
        TArray<FString> StagedFiles;
        if (!FFileSystem::EnumerateFilesRecursively(
                CookedShaderDirectory, FString(), StagedFiles, OutError))
            return SetError(OutError, "Could not enumerate cooked shader output.");

        std::set<std::string> StagedShaderFiles;
        for (const FString& RawRelative : StagedFiles)
        {
            const FString Relative = NormalizePath(RawRelative);
            if (IsHiddenOrPackagingArtifact(Relative))
                continue;
            if (!IsSafeRelativePath(Relative))
                return SetError(OutError, "A cooked shader artifact has an invalid relative path.");
            StagedShaderFiles.insert(std::string(Relative.CStr()));
        }
        if (!StagedShaderFiles.empty()
            && !StagedShaderFiles.contains("ShaderCatalog.json"))
            return SetError(OutError, "Cooked shader output is missing ShaderCatalog.json.");

        if (StagedShaderFiles.contains("ShaderCatalog.json"))
        {
            TArray<uint8_t> CatalogBytes;
            const FString CatalogFile = FPaths::Combine(
                CookedShaderDirectory, FString("ShaderCatalog.json"));
            if (!FFileSystem::ReadFile(
                    CatalogFile, CatalogBytes, 64ull * 1024ull * 1024ull, OutError)
                || CatalogBytes.IsEmpty())
                return SetError(OutError, "The cooked shader catalog is missing, unreadable, or empty.");
            const std::string CatalogJson(
                reinterpret_cast<const char*>(CatalogBytes.GetData()),
                static_cast<std::size_t>(CatalogBytes.Num()));
            int32_t RecordCount = 0;
            if (!ValidateShaderCatalog(CatalogJson, StagedShaderFiles, RecordCount, OutError))
                return false;
        }

        for (const FString& RawRelative : StagedFiles)
        {
            const FString Relative = NormalizePath(RawRelative);
            if (IsHiddenOrPackagingArtifact(Relative))
                continue;
            const FString VirtualPath = FString(
                (std::string("Shaders/") + Relative.CStr()).c_str());
            FPendingEntry Entry;
            Entry.VirtualPath = VirtualPath;
            Entry.Type = FString("Shader");
            Entry.SourceFile = FPaths::Combine(CookedShaderDirectory, RawRelative);
            if (!PendingPaths.insert(std::string(VirtualPath.CStr())).second)
                return SetError(OutError, "Cooked shader artifacts collide with another packaged content path.");
            PendingEntries.push_back(std::move(Entry));
        }
    }

    struct FArchiveGroup
    {
        const char* Type = nullptr;
        const char* Name = nullptr;
        std::vector<const FPendingEntry*> Entries;
    };
    FArchiveGroup Groups[] = {
        { "Asset", "Assets.tpak", {} },
        { "Map", "Maps.tpak", {} },
        { "Shader", "Shaders.tpak", {} },
        { "Data", "Data.tpak", {} }
    };
    for (const FPendingEntry& Entry : PendingEntries)
    {
        bool bAssigned = false;
        for (FArchiveGroup& Group : Groups)
        {
            if (Entry.Type == Group.Type)
            {
                Group.Entries.push_back(&Entry);
                bAssigned = true;
                break;
            }
        }
        if (!bAssigned)
            return SetError(OutError, "A packaged content entry has an unsupported content type.");
    }

    FContentManifestData Manifest;
    Manifest.FormatVersion = 1;
    Manifest.PackagePath = PackagePath;
    Manifest.ProjectName = ProjectName;

    int32_t TotalEntryCount = 0;
    TArray<FContentPackageArchiveSummary> ArchiveSummaries;
    for (FArchiveGroup& Group : Groups)
    {
        if (Group.Entries.empty())
            continue;

        TArray<FContentArchiveInput> Inputs;
        Inputs.Reserve(static_cast<int32_t>(Group.Entries.size()));
        for (const FPendingEntry* Entry : Group.Entries)
        {
            FContentArchiveInput Input;
            Input.Path = Entry->VirtualPath;
            Input.Type = Entry->Type;
            Input.PersistentID = Entry->PersistentID;
            Input.SourceFile = Entry->SourceFile;
            Inputs.Add(eastl::move(Input));
        }

        const FString ArchivePath = FPaths::Combine(
            OutputContentDirectory, FString(Group.Name));
        if (!FContentArchive::Write(ArchivePath, Inputs, OutError))
            return SetError(OutError, "Could not write a packaged content archive.");

        FContentManifestArchive ManifestArchive;
        ManifestArchive.Name = FString(Group.Name);
        ManifestArchive.Type = FString(Group.Type);
        ManifestArchive.EntryCount = Inputs.Num();
        Manifest.Archives.Add(ManifestArchive);

        FContentPackageArchiveSummary Summary;
        Summary.Name = ManifestArchive.Name;
        Summary.Type = ManifestArchive.Type;
        Summary.EntryCount = ManifestArchive.EntryCount;
        ArchiveSummaries.Add(Summary);
        TotalEntryCount += ManifestArchive.EntryCount;
    }

    const std::vector<uint8_t> DescriptorBytes =
        BuildPackageDescriptor(PackagePath, PersistentID);
    TArray<uint8_t> DescriptorArray;
    DescriptorArray.SetNum(static_cast<int32_t>(DescriptorBytes.size()));
    if (!DescriptorBytes.empty())
    {
        std::memcpy(DescriptorArray.GetData(),
            DescriptorBytes.data(), DescriptorBytes.size());
    }
    if (!FFileSystem::WriteFileAtomically(
            OutputDescriptorPath, DescriptorArray, OutError))
        return SetError(OutError, "Could not write the packaged .tpackage descriptor.");

    const FString ManifestPath = FPaths::Combine(
        OutputContentDirectory, FString(ContentManifestFileName));
    if (!FContentManifest::WriteToFile(ManifestPath, Manifest, OutError))
        return SetError(OutError, "Could not write the packaged content manifest.");

    if (OutResult)
    {
        OutResult->Archives = eastl::move(ArchiveSummaries);
        OutResult->EntryCount = TotalEntryCount;
    }
    return true;
}
