#pragma once
#include "ConfigAPI.h"
#include "Containers/String.h"
#include "Containers/Map.h"

class Config_API FConfigFile
{
public:
    static bool LoadFromFile(const FString& Path, FConfigFile& Out, FString* OutError = nullptr);
    static bool Parse(const FString& InText, FConfigFile& Out, FString* OutError = nullptr);
    bool SaveToFile(const FString& Path, FString* OutError = nullptr) const;
    void MergeFrom(const FConfigFile& HigherPriority);
    void SetValue(const char* Section, const char* Key, const FString& Value);
    bool HasValue(const char* Section, const char* Key) const;
    FString GetValue(const char* Section, const char* Key, const FString& Default = FString()) const;
    int32_t Num() const { return Entries.Num(); }

private:
    static FString MakeKey(const char* Section, const char* Key);
    TMap<FString, FString> Entries;
};
