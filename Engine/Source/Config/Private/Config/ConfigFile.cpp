#include "Config/ConfigFile.h"
#include "Misc/FileSystem.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace
{
    bool IsSpace(char Character)
    {
        return Character == ' ' || Character == '\t' || Character == '\r' ||
               Character == '\n' || Character == '\v' || Character == '\f';
    }

    std::string Trim(const std::string& Value)
    {
        std::size_t Begin = 0;
        while (Begin < Value.size() && IsSpace(Value[Begin]))
        {
            ++Begin;
        }

        std::size_t End = Value.size();
        while (End > Begin && IsSpace(Value[End - 1]))
        {
            --End;
        }

        return Value.substr(Begin, End - Begin);
    }

    std::string LowerAscii(std::string Value)
    {
        for (char& Character : Value)
        {
            if (Character >= 'A' && Character <= 'Z')
            {
                Character = static_cast<char>(Character - 'A' + 'a');
            }
        }
        return Value;
    }

    std::string NormalizeName(const std::string& Value)
    {
        return LowerAscii(Trim(Value));
    }

    bool Fail(FString* OutError, int LineNumber, const std::string& Message)
    {
        if (OutError)
        {
            *OutError = FString(std::format("line {}: {}", LineNumber, Message).c_str());
        }
        return false;
    }
}

FString FConfigFile::MakeKey(const char* Section, const char* Key)
{
    std::string Combined = NormalizeName(Section ? Section : "");
    Combined.push_back('\x1f');   // unit separator: cannot appear in an authored name
    Combined += NormalizeName(Key ? Key : "");
    return FString(Combined.c_str());
}

bool FConfigFile::LoadFromFile(const FString& Path, FConfigFile& Out, FString* OutError)
{
    Out.Entries.Empty();
    if (OutError)
    {
        OutError->Empty();
    }

    if (Path.IsEmpty())
    {
        if (OutError)
        {
            *OutError = FString("Config path is empty.");
        }
        return false;
    }

    TArray<uint8_t> Bytes;
    if (!FFileSystem::ReadFile(Path, Bytes, 16ull * 1024ull * 1024ull, OutError))
        return false;

    const std::string Text(
        reinterpret_cast<const char*>(Bytes.GetData()),
        static_cast<std::size_t>(Bytes.Num()));
    return Parse(FString(eastl::string(Text.c_str(), Text.size())), Out, OutError);
}

bool FConfigFile::Parse(const FString& InText, FConfigFile& Out, FString* OutError)
{
    Out.Entries.Empty();
    if (OutError)
    {
        OutError->Empty();
    }

    // Parse into temporary storage. A malformed later line must never expose a
    // partially parsed configuration to the caller.
    FConfigFile Parsed;

    const std::string Text(InText.CStr(), static_cast<std::size_t>(InText.Len()));
    std::string CurrentSection;
    std::size_t Cursor = 0;
    int LineNumber = 0;

    while (Cursor <= Text.size())
    {
        const std::size_t LineEnd = Text.find('\n', Cursor);
        std::string Line = (LineEnd == std::string::npos)
            ? Text.substr(Cursor)
            : Text.substr(Cursor, LineEnd - Cursor);

        if (!Line.empty() && Line.back() == '\r')
        {
            Line.pop_back();
        }
        ++LineNumber;

        const std::string Trimmed = Trim(Line);
        if (!Trimmed.empty() && Trimmed.front() != ';' && Trimmed.front() != '#')
        {
            if (Trimmed.front() == '[')
            {
                if (Trimmed.back() != ']')
                {
                    Out.Entries.Empty();
                    return Fail(OutError, LineNumber, "section header is missing ']'");
                }
                CurrentSection = NormalizeName(Trimmed.substr(1, Trimmed.size() - 2));
            }
            else
            {
                const std::size_t Equals = Trimmed.find('=');
                if (Equals == std::string::npos)
                {
                    Out.Entries.Empty();
                    return Fail(OutError, LineNumber, "expected 'Key=Value'");
                }

                const std::string Key = NormalizeName(Trimmed.substr(0, Equals));
                if (Key.empty())
                {
                    Out.Entries.Empty();
                    return Fail(OutError, LineNumber, "key is empty");
                }

                std::string Value = Trim(Trimmed.substr(Equals + 1));
                if (Value.size() >= 2 &&
                    ((Value.front() == '"' && Value.back() == '"') ||
                     (Value.front() == '\'' && Value.back() == '\'')))
                {
                    Value = Value.substr(1, Value.size() - 2);
                }

                Parsed.Entries.Add(MakeKey(CurrentSection.c_str(), Key.c_str()), FString(Value.c_str()));
            }
        }

        if (LineEnd == std::string::npos)
        {
            break;
        }
        Cursor = LineEnd + 1;
    }

    Out.Entries = std::move(Parsed.Entries);
    return true;
}

bool FConfigFile::HasValue(const char* Section, const char* Key) const
{
    if (!Key || !*Key)
    {
        return false;
    }
    return Entries.Contains(MakeKey(Section, Key));
}

FString FConfigFile::GetValue(const char* Section, const char* Key, const FString& Default) const
{
    if (!Key || !*Key)
    {
        return Default;
    }

    const FString* Found = Entries.Find(MakeKey(Section, Key));
    return Found ? *Found : Default;
}


void FConfigFile::SetValue(const char* Section, const char* Key, const FString& Value)
{
    if (!Key || !*Key)
        return;
    Entries[MakeKey(Section, Key)] = Value;
}

void FConfigFile::MergeFrom(const FConfigFile& HigherPriority)
{
    for (auto It = HigherPriority.Entries.begin(); It != HigherPriority.Entries.end(); ++It)
        Entries[It->first] = It->second;
}

bool FConfigFile::SaveToFile(const FString& Path, FString* OutError) const
{
    if (OutError)
        OutError->Empty();
    if (Path.IsEmpty())
    {
        if (OutError)
            *OutError = FString("Config save path is empty.");
        return false;
    }

    for (auto It = Entries.begin(); It != Entries.end(); ++It)
    {
        const std::string Value(It->second.CStr(), static_cast<std::size_t>(It->second.Len()));
        if (Value.find_first_of("\r\n") != std::string::npos)
        {
            if (OutError)
                *OutError = FString("Config values containing line breaks cannot be serialized.");
            return false;
        }
    }

    // TMap is unordered, so sort the flattened keys before writing to keep
    // serialized files deterministic across runs and platforms.
    std::vector<std::pair<std::string, std::string>> SerializedEntries;
    SerializedEntries.reserve(static_cast<std::size_t>(Entries.Num()));
    for (auto It = Entries.begin(); It != Entries.end(); ++It)
    {
        SerializedEntries.emplace_back(
            std::string(It->first.CStr(), static_cast<std::size_t>(It->first.Len())),
            std::string(It->second.CStr(), static_cast<std::size_t>(It->second.Len())));
    }
    std::sort(SerializedEntries.begin(), SerializedEntries.end(),
        [](const auto& A, const auto& B) { return A.first < B.first; });

    std::string CurrentSection;
    bool bHasSection = false;
    for (const auto& Entry : SerializedEntries)
    {
        const std::string& Combined = Entry.first;
        const std::size_t Separator = Combined.find('\x1f');
        const std::string Section = Separator == std::string::npos ? std::string() : Combined.substr(0, Separator);
        const std::string Key = Separator == std::string::npos ? Combined : Combined.substr(Separator + 1);
        if (!bHasSection || Section != CurrentSection)
        {
            if (bHasSection)
                Output << '\n';
            if (!Section.empty())
                Output << '[' << Section << "]\n";
            CurrentSection = Section;
            bHasSection = true;
        }

        Output << Key << '=';
        Output << Entry.second << '\n';
    }

    std::string SerializedText;
    for (const auto& Entry : SerializedEntries)
    {
        const std::string& Combined = Entry.first;
        const std::size_t Separator = Combined.find('\\x1f');
        const std::string Section = Separator == std::string::npos ? std::string() : Combined.substr(0, Separator);
        const std::string Key = Separator == std::string::npos ? Combined : Combined.substr(Separator + 1);
        if (!bHasSection || Section != CurrentSection)
        {
            if (bHasSection)
                SerializedText.push_back('\\n');
            if (!Section.empty())
            {
                SerializedText.push_back('[');
                SerializedText += Section;
                SerializedText += "]\\n";
            }
            CurrentSection = Section;
            bHasSection = true;
        }
        SerializedText += Key;
        SerializedText.push_back('=');
        SerializedText += Entry.second;
        SerializedText.push_back('\\n');
    }

    TArray<uint8_t> Bytes;
    Bytes.SetNum(static_cast<int32_t>(SerializedText.size()));
    if (!SerializedText.empty())
        std::copy(SerializedText.begin(), SerializedText.end(), reinterpret_cast<char*>(Bytes.GetData()));
    return FFileSystem::WriteFileAtomically(Path, Bytes, OutError);
}
