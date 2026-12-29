#include "Misc/ContentArchive.h"

#include "Misc/ContentCodec.h"
#include "Misc/FileSystem.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    constexpr char ArchiveMagic[4] = { 'T', 'P', 'A', 'K' };
    constexpr uint32_t ArchiveVersion = 1;
    constexpr uint32_t ArchiveHeaderSize = 48;
    constexpr uint64_t MaximumIndexBytes = 256ull * 1024ull * 1024ull;
    constexpr uint64_t MaximumEntryBytes = 1024ull * 1024ull * 1024ull;

    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Content archive operation failed.");
        return false;
    }

    void ClearError(FString* OutError)
    {
        if (OutError)
            OutError->Empty();
    }

    void WriteU32(std::vector<uint8_t>& Out, uint32_t Value)
    {
        for (int Shift = 0; Shift < 32; Shift += 8)
            Out.push_back(static_cast<uint8_t>((Value >> Shift) & 0xFFu));
    }

    void WriteU64(std::vector<uint8_t>& Out, uint64_t Value)
    {
        for (int Shift = 0; Shift < 64; Shift += 8)
            Out.push_back(static_cast<uint8_t>((Value >> Shift) & 0xFFu));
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

    bool ReadU64(const uint8_t* Data, std::size_t Size, std::size_t& Position, uint64_t& OutValue)
    {
        if (Position > Size || Size - Position < 8)
            return false;
        uint64_t Value = 0;
        for (int Index = 0; Index < 8; ++Index)
            Value |= static_cast<uint64_t>(Data[Position + Index]) << (Index * 8);
        Position += 8;
        OutValue = Value;
        return true;
    }

    void WriteString(std::vector<uint8_t>& Out, const FString& Value)
    {
        const std::size_t Length = static_cast<std::size_t>(Value.Len());
        WriteU32(Out, static_cast<uint32_t>(Length));
        if (Length > 0)
        {
            const char* Text = Value.CStr();
            Out.insert(Out.end(), reinterpret_cast<const uint8_t*>(Text),
                reinterpret_cast<const uint8_t*>(Text) + Length);
        }
    }

    bool ReadString(
        const uint8_t* Data,
        std::size_t Size,
        std::size_t& Position,
        FString& OutValue,
        std::size_t MaximumLength = 64ull * 1024ull)
    {
        uint32_t Length = 0;
        if (!ReadU32(Data, Size, Position, Length))
            return false;
        if (Length > MaximumLength || Length > Size - Position)
            return false;
        if (Length > 0)
        {
            OutValue = FString(
                reinterpret_cast<const char*>(Data + Position),
                static_cast<std::size_t>(Length));
        }
        else
        {
            OutValue.Empty();
        }
        Position += Length;
        return true;
    }

    bool IsSafeRelativePath(const FString& Path)
    {
        const std::string_view Text(Path.CStr(), static_cast<std::size_t>(Path.Len()));
        if (Text.empty() || Text.front() == '/' || Text.back() == '/')
            return false;
        if (Path.Len() > 512)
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

    bool IsSafeFileName(const FString& Name)
    {
        if (Name.IsEmpty() || Name == "." || Name == "..")
            return false;
        const std::string_view Text(Name.CStr(), static_cast<std::size_t>(Name.Len()));
        if (Text.front() == '/' || Text.back() == '/')
            return false;
        for (const unsigned char Character : Text)
        {
            if (Character < 0x20u || Character == '/' || Character == '\\' ||
                Character == ':' || Character == '?' || Character == '*' ||
                Character == '"' || Character == '<' || Character == '>' ||
                Character == '|')
                return false;
        }
        return true;
    }

    std::string EscapeJson(const std::string& Value)
    {
        static constexpr char Hex[] = "0123456789abcdef";
        std::string Result;
        Result.reserve(Value.size() + 8);
        for (const unsigned char Character : Value)
        {
            switch (Character)
            {
            case '"': Result += "\\\""; break;
            case '\\': Result += "\\\\"; break;
            case '\b': Result += "\\b"; break;
            case '\f': Result += "\\f"; break;
            case '\n': Result += "\\n"; break;
            case '\r': Result += "\\r"; break;
            case '\t': Result += "\\t"; break;
            default:
                if (Character < 0x20u)
                {
                    Result += "\\u00";
                    Result += Hex[(Character >> 4) & 0xF];
                    Result += Hex[Character & 0xF];
                }
                else
                {
                    Result += static_cast<char>(Character);
                }
                break;
            }
        }
        return Result;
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

    bool ReadJsonUIntField(
        const std::string& Object,
        const char* FieldName,
        uint64_t& OutValue)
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
        if (Position >= Object.size())
            return false;
        if (Object[Position] < '0' || Object[Position] > '9')
            return false;
        uint64_t Value = 0;
        while (Position < Object.size()
            && Object[Position] >= '0' && Object[Position] <= '9')
        {
            const uint64_t Digit = static_cast<uint64_t>(Object[Position] - '0');
            if (Value > (std::numeric_limits<uint64_t>::max() - Digit) / 10u)
                return false;
            Value = Value * 10u + Digit;
            ++Position;
        }
        OutValue = Value;
        return true;
    }
}

bool FContentArchive::Write(
    const FString& ArchivePath,
    const TArray<FContentArchiveInput>& Inputs,
    FString* OutError)
{
    ClearError(OutError);
    if (ArchivePath.IsEmpty())
        return SetError(OutError, "The content archive path is empty.");

    std::vector<const FContentArchiveInput*> Sorted;
    Sorted.reserve(static_cast<std::size_t>(Inputs.Num()));
    for (int32_t Index = 0; Index < Inputs.Num(); ++Index)
    {
        const FContentArchiveInput& Input = Inputs[Index];
        if (!IsSafeRelativePath(Input.Path) || Input.Type.IsEmpty()
            || Input.SourceFile.IsEmpty())
            return SetError(OutError, "An archive entry has an invalid path, type, or source file.");
        if (Input.Path.Len() > 1024 || Input.Type.Len() > 64
            || Input.PersistentID.Len() > 256)
            return SetError(OutError, "An archive entry's metadata exceeds the supported size.");
        Sorted.push_back(&Input);
    }
    std::sort(Sorted.begin(), Sorted.end(),
        [](const FContentArchiveInput* A, const FContentArchiveInput* B)
        {
            return A->Path.GetInternal() < B->Path.GetInternal();
        });
    for (std::size_t Index = 1; Index < Sorted.size(); ++Index)
    {
        if (Sorted[Index - 1]->Path == Sorted[Index]->Path)
            return SetError(OutError, "The content archive contains duplicate entry paths.");
    }

    std::vector<uint8_t> Output;
    Output.resize(ArchiveHeaderSize, 0);
    std::vector<FContentArchiveEntryInfo> EntryInfos;
    EntryInfos.reserve(Sorted.size());

    for (const FContentArchiveInput* Input : Sorted)
    {
        uint64_t SourceSize = 0;
        if (!FFileSystem::GetFileSize(Input->SourceFile, SourceSize, OutError))
            return SetError(OutError, "Could not inspect an archive source file.");
        if (SourceSize > MaximumEntryBytes
            || SourceSize > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
            return SetError(OutError, "An archive source file exceeds the supported size.");

        TArray<uint8_t> SourceBytes;
        if (!FFileSystem::ReadFile(
                Input->SourceFile, SourceBytes, MaximumEntryBytes, OutError))
            return SetError(OutError, "Could not read an archive source file.");

        FContentArchiveEntryInfo Info;
        Info.Path = Input->Path;
        Info.Type = Input->Type;
        Info.PersistentID = Input->PersistentID;
        Info.Offset = Output.size();
        Info.UncompressedSize = static_cast<uint64_t>(SourceBytes.Num());
        Info.Checksum = TelosContentCodec::Fnv1a64(
            SourceBytes.GetData(), static_cast<std::size_t>(SourceBytes.Num()));

        TArray<uint8_t> Compressed;
        const bool bCompressed = SourceBytes.Num() > 0
            && TelosContentCodec::CompressLz4Block(
                SourceBytes.GetData(), static_cast<std::size_t>(SourceBytes.Num()), Compressed)
            && static_cast<uint64_t>(Compressed.Num()) < Info.UncompressedSize;
        if (bCompressed)
        {
            Info.Codec = TelosContentCodec::CodecLZ4Block;
            Info.CompressedSize = static_cast<uint64_t>(Compressed.Num());
            Output.insert(Output.end(), Compressed.GetData(),
                Compressed.GetData() + Compressed.Num());
        }
        else
        {
            Info.Codec = TelosContentCodec::CodecNone;
            Info.CompressedSize = Info.UncompressedSize;
            Output.insert(Output.end(), SourceBytes.GetData(),
                SourceBytes.GetData() + SourceBytes.Num());
        }
        EntryInfos.push_back(Info);
    }

    const uint64_t IndexOffset = Output.size();
    std::vector<uint8_t> Index;
    for (const FContentArchiveEntryInfo& Info : EntryInfos)
    {
        WriteString(Index, Info.Path);
        WriteString(Index, Info.Type);
        WriteString(Index, Info.PersistentID);
        WriteU64(Index, Info.Offset);
        WriteU64(Index, Info.CompressedSize);
        WriteU64(Index, Info.UncompressedSize);
        WriteU64(Index, Info.Checksum);
        WriteU32(Index, Info.Codec);
        WriteU32(Index, Info.Flags);
    }

    const uint64_t IndexChecksum =
        TelosContentCodec::Fnv1a64(Index.data(), Index.size());
    Output.insert(Output.end(), Index.begin(), Index.end());

    // Patch the fixed header.
    std::memcpy(Output.data(), ArchiveMagic, 4);
    const uint32_t Version = ArchiveVersion;
    const uint32_t Flags = 0;
    const uint32_t EntryCount = static_cast<uint32_t>(EntryInfos.size());
    const uint32_t Reserved = 0;
    std::size_t Position = 4;
    auto PatchU32 = [&](uint32_t Value)
    {
        for (int Shift = 0; Shift < 32; Shift += 8)
            Output[Position++] = static_cast<uint8_t>((Value >> Shift) & 0xFFu);
    };
    auto PatchU64 = [&](uint64_t Value)
    {
        for (int Shift = 0; Shift < 64; Shift += 8)
            Output[Position++] = static_cast<uint8_t>((Value >> Shift) & 0xFFu);
    };
    PatchU32(Version);
    PatchU32(Flags);
    PatchU32(EntryCount);
    PatchU32(Reserved);
    PatchU64(IndexOffset);
    PatchU64(Index.size());
    PatchU64(IndexChecksum);

    if (Output.size() > static_cast<std::size_t>(TArray<uint8_t>::MaxSize))
        return SetError(OutError, "The content archive exceeds the supported size.");

    TArray<uint8_t> FinalBytes;
    FinalBytes.SetNum(static_cast<int32_t>(Output.size()));
    if (!Output.empty())
        std::memcpy(FinalBytes.GetData(), Output.data(), Output.size());
    if (!FFileSystem::WriteFileAtomically(ArchivePath, FinalBytes, OutError))
        return SetError(OutError, "Could not write the content archive atomically.");
    return true;
}

bool FContentArchive::Open(const FString& InArchivePath, FString* OutError)
{
    ClearError(OutError);
    Close();
    if (InArchivePath.IsEmpty())
        return SetError(OutError, "The content archive path is empty.");

    uint64_t FileSize = 0;
    if (!FFileSystem::GetFileSize(InArchivePath, FileSize, OutError)
        || FileSize < ArchiveHeaderSize)
        return SetError(OutError, "The content archive is missing, unreadable, or truncated.");

    TArray<uint8_t> HeaderBytes;
    if (!FFileSystem::ReadFileRange(
            InArchivePath, 0, ArchiveHeaderSize, HeaderBytes, OutError)
        || HeaderBytes.Num() != static_cast<int32_t>(ArchiveHeaderSize))
        return SetError(OutError, "Could not read the content archive header.");

    const uint8_t* Header = HeaderBytes.GetData();
    if (std::memcmp(Header, ArchiveMagic, 4) != 0)
        return SetError(OutError, "The content archive header magic is invalid.");

    std::size_t Position = 4;
    uint32_t Version = 0;
    uint32_t Flags = 0;
    uint32_t EntryCount = 0;
    uint32_t Reserved = 0;
    uint64_t IndexOffset = 0;
    uint64_t IndexSize = 0;
    uint64_t IndexChecksum = 0;
    if (!ReadU32(Header, static_cast<std::size_t>(ArchiveHeaderSize), Position, Version)
        || !ReadU32(Header, static_cast<std::size_t>(ArchiveHeaderSize), Position, Flags)
        || !ReadU32(Header, static_cast<std::size_t>(ArchiveHeaderSize), Position, EntryCount)
        || !ReadU32(Header, static_cast<std::size_t>(ArchiveHeaderSize), Position, Reserved)
        || !ReadU64(Header, static_cast<std::size_t>(ArchiveHeaderSize), Position, IndexOffset)
        || !ReadU64(Header, static_cast<std::size_t>(ArchiveHeaderSize), Position, IndexSize)
        || !ReadU64(Header, static_cast<std::size_t>(ArchiveHeaderSize), Position, IndexChecksum))
        return SetError(OutError, "The content archive header is malformed.");

    if (Version != ArchiveVersion || Flags != 0 || Reserved != 0)
        return SetError(OutError, "The content archive version or flags are unsupported.");
    if (IndexOffset < ArchiveHeaderSize || IndexOffset > FileSize)
        return SetError(OutError, "The content archive index offset is invalid.");
    if (IndexSize > MaximumIndexBytes
        || IndexSize != FileSize - IndexOffset
        || IndexSize > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        return SetError(OutError, "The content archive index size is invalid.");
    if (EntryCount > 1000000u)
        return SetError(OutError, "The content archive declares too many entries.");

    TArray<uint8_t> IndexBytes;
    if (IndexSize > 0
        && !FFileSystem::ReadFileRange(
            InArchivePath, IndexOffset, IndexSize, IndexBytes, OutError))
        return SetError(OutError, "Could not read the content archive index.");

    if (TelosContentCodec::Fnv1a64(
            IndexBytes.GetData(), static_cast<std::size_t>(IndexBytes.Num())) != IndexChecksum)
        return SetError(OutError, "The content archive index checksum does not match.");

    TArray<FContentArchiveEntryInfo> ParsedEntries;
    ParsedEntries.Reserve(static_cast<int32_t>(EntryCount));
    TMap<FString, int32_t> ParsedIndices;
    std::size_t IndexPosition = 0;
    const uint8_t* IndexData = IndexBytes.GetData();
    const std::size_t IndexByteCount = static_cast<std::size_t>(IndexBytes.Num());
    for (uint32_t EntryIndex = 0; EntryIndex < EntryCount; ++EntryIndex)
    {
        FContentArchiveEntryInfo Info;
        if (!ReadString(IndexData, IndexByteCount, IndexPosition, Info.Path)
            || !ReadString(IndexData, IndexByteCount, IndexPosition, Info.Type, 64)
            || !ReadString(IndexData, IndexByteCount, IndexPosition, Info.PersistentID, 256)
            || !ReadU64(IndexData, IndexByteCount, IndexPosition, Info.Offset)
            || !ReadU64(IndexData, IndexByteCount, IndexPosition, Info.CompressedSize)
            || !ReadU64(IndexData, IndexByteCount, IndexPosition, Info.UncompressedSize)
            || !ReadU64(IndexData, IndexByteCount, IndexPosition, Info.Checksum)
            || !ReadU32(IndexData, IndexByteCount, IndexPosition, Info.Codec)
            || !ReadU32(IndexData, IndexByteCount, IndexPosition, Info.Flags))
            return SetError(OutError, "The content archive index is truncated or malformed.");

        if (!IsSafeRelativePath(Info.Path) || Info.Type.IsEmpty()
            || Info.UncompressedSize > MaximumEntryBytes
            || Info.CompressedSize > MaximumEntryBytes
            || Info.Flags != 0
            || (Info.Codec != TelosContentCodec::CodecNone
                && Info.Codec != TelosContentCodec::CodecLZ4Block))
            return SetError(OutError, "A content archive entry has invalid metadata.");

        if (Info.Codec == TelosContentCodec::CodecNone
            && Info.CompressedSize != Info.UncompressedSize)
            return SetError(OutError, "An uncompressed content archive entry has mismatched sizes.");
        if (Info.Codec == TelosContentCodec::CodecLZ4Block
            && (Info.UncompressedSize == 0 || Info.CompressedSize == 0))
            return SetError(OutError, "A compressed content archive entry has an invalid size.");

        if (Info.Offset < ArchiveHeaderSize || Info.Offset > IndexOffset
            || Info.CompressedSize > IndexOffset - Info.Offset)
            return SetError(OutError, "A content archive entry points outside the data region.");
        if (ParsedIndices.Contains(Info.Path))
            return SetError(OutError, "The content archive contains duplicate entry paths.");

        ParsedIndices.Add(Info.Path, ParsedEntries.Num());
        ParsedEntries.Add(eastl::move(Info));
    }
    if (IndexPosition != IndexByteCount)
        return SetError(OutError, "The content archive index contains trailing bytes.");

    ArchivePath = InArchivePath;
    ArchiveSize = FileSize;
    Entries = eastl::move(ParsedEntries);
    EntryIndices = eastl::move(ParsedIndices);
    bOpen = true;
    return true;
}

void FContentArchive::Close()
{
    bOpen = false;
    ArchivePath.Empty();
    ArchiveSize = 0;
    Entries.Empty();
    EntryIndices.Empty();
}

const FContentArchiveEntryInfo* FContentArchive::FindEntry(const FString& Path) const
{
    const int32_t* Index = EntryIndices.Find(Path);
    return Index && *Index >= 0 && *Index < Entries.Num() ? &Entries[*Index] : nullptr;
}

bool FContentArchive::ReadEntryUnchecked(
    const FContentArchiveEntryInfo& Entry,
    TArray<uint8_t>& OutBytes,
    FString* OutError) const
{
    OutBytes.Empty();
    if (Entry.UncompressedSize > MaximumEntryBytes
        || Entry.UncompressedSize > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        return SetError(OutError, "The content archive entry exceeds the supported size.");

    TArray<uint8_t> CompressedBytes;
    if (Entry.CompressedSize > 0
        && !FFileSystem::ReadFileRange(
            ArchivePath, Entry.Offset, Entry.CompressedSize, CompressedBytes, OutError))
        return SetError(OutError, "Could not read the content archive entry.");

    if (Entry.Codec == TelosContentCodec::CodecNone)
    {
        if (static_cast<uint64_t>(CompressedBytes.Num()) != Entry.UncompressedSize)
            return SetError(OutError, "The content archive entry size does not match its index.");
        OutBytes = eastl::move(CompressedBytes);
    }
    else
    {
        TArray<uint8_t> Decompressed;
        Decompressed.SetNum(static_cast<int32_t>(Entry.UncompressedSize));
        if (!TelosContentCodec::DecompressLz4Block(
                CompressedBytes.GetData(),
                static_cast<std::size_t>(CompressedBytes.Num()),
                Decompressed.GetData(),
                static_cast<std::size_t>(Entry.UncompressedSize)))
            return SetError(OutError, "The content archive entry could not be decompressed.");
        OutBytes = eastl::move(Decompressed);
    }

    if (TelosContentCodec::Fnv1a64(
            OutBytes.GetData(), static_cast<std::size_t>(OutBytes.Num())) != Entry.Checksum)
    {
        OutBytes.Empty();
        return SetError(OutError, "The content archive entry checksum does not match.");
    }
    return true;
}

bool FContentArchive::ReadEntry(
    const FString& Path,
    TArray<uint8_t>& OutBytes,
    uint64_t MaximumBytes,
    FString* OutError) const
{
    ClearError(OutError);
    OutBytes.Empty();
    if (!bOpen)
        return SetError(OutError, "The content archive is not open.");
    const FContentArchiveEntryInfo* Entry = FindEntry(Path);
    if (!Entry)
        return SetError(OutError, "The requested file is not present in the content archive.");
    if (Entry->UncompressedSize > MaximumBytes)
        return SetError(OutError, "The requested file exceeds the supported size limit.");
    return ReadEntryUnchecked(*Entry, OutBytes, OutError);
}

bool FContentArchive::ReadEntryRange(
    const FString& Path,
    uint64_t Offset,
    uint64_t RequestedBytes,
    TArray<uint8_t>& OutBytes,
    FString* OutError) const
{
    ClearError(OutError);
    OutBytes.Empty();
    if (!bOpen)
        return SetError(OutError, "The content archive is not open.");
    const FContentArchiveEntryInfo* Entry = FindEntry(Path);
    if (!Entry)
        return SetError(OutError, "The requested file is not present in the content archive.");
    if (Offset > Entry->UncompressedSize
        || RequestedBytes > Entry->UncompressedSize - Offset)
        return SetError(OutError, "The requested range lies outside the content archive entry.");
    if (RequestedBytes > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        return SetError(OutError, "The requested range exceeds the supported size limit.");

    if (Entry->Codec == TelosContentCodec::CodecNone)
    {
        if (RequestedBytes == 0)
            return true;
        if (!FFileSystem::ReadFileRange(
                ArchivePath, Entry->Offset + Offset, RequestedBytes, OutBytes, OutError))
            return SetError(OutError, "Could not read the requested content archive range.");
        return true;
    }

    TArray<uint8_t> FullEntry;
    if (!ReadEntryUnchecked(*Entry, FullEntry, OutError))
        return false;
    if (RequestedBytes > 0)
    {
        OutBytes.SetNum(static_cast<int32_t>(RequestedBytes));
        std::memcpy(OutBytes.GetData(), FullEntry.GetData() + Offset,
            static_cast<std::size_t>(RequestedBytes));
    }
    return true;
}

bool FContentArchive::ReadEntryPrefix(
    const FString& Path,
    TArray<uint8_t>& OutBytes,
    uint64_t MaximumBytes,
    FString* OutError) const
{
    ClearError(OutError);
    OutBytes.Empty();
    if (!bOpen)
        return SetError(OutError, "The content archive is not open.");
    const FContentArchiveEntryInfo* Entry = FindEntry(Path);
    if (!Entry)
        return SetError(OutError, "The requested file is not present in the content archive.");
    const uint64_t PrefixSize = Entry->UncompressedSize < MaximumBytes
        ? Entry->UncompressedSize : MaximumBytes;
    if (PrefixSize == Entry->UncompressedSize)
        return ReadEntryUnchecked(*Entry, OutBytes, OutError);
    return ReadEntryRange(Path, 0, PrefixSize, OutBytes, OutError);
}

bool FContentManifest::LoadFromFile(
    const FString& ManifestPath,
    FContentManifestData& OutManifest,
    FString* OutError)
{
    ClearError(OutError);
    OutManifest = FContentManifestData();
    if (ManifestPath.IsEmpty())
        return SetError(OutError, "The content manifest path is empty.");

    TArray<uint8_t> Bytes;
    if (!FFileSystem::ReadFile(ManifestPath, Bytes, 16ull * 1024ull * 1024ull, OutError)
        || Bytes.IsEmpty())
        return SetError(OutError, "The content manifest is missing, unreadable, or empty.");

    const std::string Json(
        reinterpret_cast<const char*>(Bytes.GetData()),
        static_cast<std::size_t>(Bytes.Num()));

    uint64_t Version = 0;
    if (!ReadJsonUIntField(Json, "formatVersion", Version) || Version != 1)
        return SetError(OutError, "The content manifest version is unsupported.");

    FContentManifestData Parsed;
    Parsed.FormatVersion = static_cast<uint32_t>(Version);

    std::string PackagePath;
    if (!ReadJsonStringField(Json, "packagePath", PackagePath) || PackagePath.empty())
        return SetError(OutError, "The content manifest package path is invalid.");
    std::string ProjectName;
    ReadJsonStringField(Json, "projectName", ProjectName);
    Parsed.PackagePath = FString(PackagePath.c_str());
    Parsed.ProjectName = FString(ProjectName.c_str());

    const std::size_t ArchivesKey = Json.find("\"archives\"");
    if (ArchivesKey == std::string::npos)
        return SetError(OutError, "The content manifest is missing its archives list.");
    const std::size_t ArrayStart = Json.find('[', ArchivesKey);
    if (ArrayStart == std::string::npos)
        return SetError(OutError, "The content manifest archives list is malformed.");

    bool bInsideString = false;
    bool bEscaped = false;
    int32_t ObjectDepth = 0;
    std::size_t ObjectStart = std::string::npos;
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
                return SetError(OutError, "The content manifest archives list is malformed.");
            if (--ObjectDepth == 0 && ObjectStart != std::string::npos)
            {
                const std::string Object = Json.substr(ObjectStart, Index - ObjectStart + 1);
                std::string Name;
                std::string Type;
                uint64_t EntryCount = 0;
                if (!ReadJsonStringField(Object, "name", Name) || Name.empty()
                    || !ReadJsonStringField(Object, "type", Type) || Type.empty()
                    || !ReadJsonUIntField(Object, "entryCount", EntryCount)
                    || EntryCount > 1000000u)
                    return SetError(OutError, "A content manifest archive record is incomplete or invalid.");

                FContentManifestArchive Archive;
                Archive.Name = FString(Name.c_str());
                Archive.Type = FString(Type.c_str());
                Archive.EntryCount = static_cast<int32_t>(EntryCount);
                if (!IsSafeFileName(Archive.Name))
                    return SetError(OutError, "A content manifest archive name is not a flat safe filename.");
                for (const FContentManifestArchive& Existing : Parsed.Archives)
                {
                    if (Existing.Name == Archive.Name)
                        return SetError(OutError, "The content manifest contains duplicate archive names.");
                }
                Parsed.Archives.Add(eastl::move(Archive));
                ObjectStart = std::string::npos;
            }
            continue;
        }
        if (Character == ']' && ObjectDepth == 0)
        {
            OutManifest = eastl::move(Parsed);
            return true;
        }
    }
    return SetError(OutError, "The content manifest archives list is unterminated.");
}

bool FContentManifest::WriteToFile(
    const FString& ManifestPath,
    const FContentManifestData& Manifest,
    FString* OutError)
{
    ClearError(OutError);
    if (ManifestPath.IsEmpty() || Manifest.PackagePath.IsEmpty()
        || Manifest.FormatVersion != 1)
        return SetError(OutError, "The content manifest data is incomplete or unsupported.");

    std::ostringstream Output;
    Output << "{\n"
           << "  \"formatVersion\": 1,\n"
           << "  \"packagePath\": \"" << EscapeJson(std::string(Manifest.PackagePath.CStr())) << "\",\n"
           << "  \"projectName\": \"" << EscapeJson(std::string(Manifest.ProjectName.CStr())) << "\",\n"
           << "  \"archives\": [";
    for (int32_t Index = 0; Index < Manifest.Archives.Num(); ++Index)
    {
        const FContentManifestArchive& Archive = Manifest.Archives[Index];
        if (!IsSafeFileName(Archive.Name) || Archive.Type.IsEmpty())
            return SetError(OutError, "A content manifest archive record is invalid.");
        Output << (Index == 0 ? "\n" : ",\n")
               << "    { \"name\": \"" << EscapeJson(std::string(Archive.Name.CStr()))
               << "\", \"type\": \"" << EscapeJson(std::string(Archive.Type.CStr()))
               << "\", \"entryCount\": " << Archive.EntryCount << " }";
    }
    if (Manifest.Archives.Num() > 0)
        Output << "\n  ";
    Output << "]\n}\n";

    const std::string Text = Output.str();
    TArray<uint8_t> Bytes;
    Bytes.SetNum(static_cast<int32_t>(Text.size()));
    if (!Text.empty())
        std::memcpy(Bytes.GetData(), Text.data(), Text.size());
    if (!FFileSystem::WriteFileAtomically(ManifestPath, Bytes, OutError))
        return SetError(OutError, "Could not write the content manifest atomically.");
    return true;
}
