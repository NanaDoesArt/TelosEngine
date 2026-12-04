#pragma once

#include "CoreAPI.h"
#include "Containers/String.h"
#include "Containers/Map.h"

// Minimal, read-only INI configuration.
//
// Format:
//
//     ; comment (a whole line starting with ';' or '#')
//     [Section]
//     Key=Value
//
// Section and key names are case-insensitive. Values are preserved verbatim except for
// surrounding whitespace and one pair of matching single or double quotes. A key written
// before any section belongs to the global section, which GetValue() reaches by passing
// nullptr or "" as Section. A later duplicate of the same section/key replaces the earlier
// value.
//
// Inline comments are deliberately not supported: a value is the rest of the line, so a
// Windows path or a class name containing '#' or ';' survives unchanged.
//
// The class only parses text. Resolving *what* a value means (a class path, a file name)
// belongs to the caller.
class Core_API FConfigFile
{
public:
    // Reads Path into Out. On failure Out is empty and OutError receives a diagnostic when
    // it is not null. A successful parse always replaces Out's previous contents.
    static bool LoadFromFile(const FString& Path, FConfigFile& Out, FString* OutError = nullptr);

    // Parses InText. Same replacement and error rules as LoadFromFile().
    static bool Parse(const FString& InText, FConfigFile& Out, FString* OutError = nullptr);

    bool HasValue(const char* Section, const char* Key) const;

    // Returns Default when the section/key pair is absent.
    FString GetValue(const char* Section, const char* Key, const FString& Default = FString()) const;

    int32_t Num() const { return Entries.Num(); }

private:
    static FString MakeKey(const char* Section, const char* Key);

    TMap<FString, FString> Entries;
};
