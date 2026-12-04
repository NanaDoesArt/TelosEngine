#include "Config/ConfigFile.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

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

    std::ifstream File(Path.CStr(), std::ios::binary);
    if (!File)
    {
        if (OutError)
        {
            *OutError = FString((std::string("Could not open config file: ") + Path.CStr()).c_str());
        }
        return false;
    }

    const std::string Text(
        (std::istreambuf_iterator<char>(File)),
        std::istreambuf_iterator<char>());

    if (File.bad())
    {
        if (OutError)
        {
            *OutError = FString((std::string("Could not read config file: ") + Path.CStr()).c_str());
        }
        return false;
    }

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
