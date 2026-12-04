#pragma once
#include "ConfigAPI.h"
#include "Config/ConfigFile.h"
#include <charconv>
#include <cstddef>
#include <string_view>
#include <concepts>
#include <system_error>
#include <type_traits>

template <typename T, typename Enable = void>
struct TConfigValueParser;

template <>
struct TConfigValueParser<FString>
{
    static bool Parse(const FString& Text, FString& Out) { Out = Text; return true; }
};

template <>
struct TConfigValueParser<bool>
{
    static bool Parse(const FString& Text, bool& Out)
    {
        const std::string_view Value(Text.CStr(), static_cast<std::size_t>(Text.Len()));
        if (Value == "true" || Value == "True" || Value == "TRUE" || Value == "1") { Out = true; return true; }
        if (Value == "false" || Value == "False" || Value == "FALSE" || Value == "0") { Out = false; return true; }
        return false;
    }
};

template <typename T>
struct TConfigValueParser<T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>>>
{
    static bool Parse(const FString& Text, T& Out)
    {
        const char* Begin = Text.CStr();
        const char* End = Begin + Text.Len();
        T Parsed{};
        const auto Result = std::from_chars(Begin, End, Parsed);
        if (Result.ec != std::errc{} || Result.ptr != End) return false;
        Out = Parsed;
        return true;
    }
};

template <typename T>
struct TConfigValueParser<T, std::enable_if_t<std::is_floating_point_v<T>>>
{
    static bool Parse(const FString& Text, T& Out)
    {
        const char* Begin = Text.CStr();
        const char* End = Begin + Text.Len();
        T Parsed{};
        const auto Result = std::from_chars(Begin, End, Parsed, std::chars_format::general);
        if (Result.ec != std::errc{} || Result.ptr != End) return false;
        Out = Parsed;
        return true;
    }
};

class Config_API FConfigSystem
{
public:
    static FConfigSystem& Get();
    bool LoadFromFile(const FString& Path, FString* OutError = nullptr);
    void Reset();

    bool IsLoaded() const { return bLoaded; }
    const FString& GetLoadedPath() const { return LoadedPath; }
    bool HasValue(const char* Section, const char* Key) const { return File.HasValue(Section, Key); }
    FString GetString(const char* Section, const char* Key, const FString& Default = FString()) const
    {
        return File.GetValue(Section, Key, Default);
    }

    template <typename T>
        requires requires(const FString& Text, T& Value)
        {
            { TConfigValueParser<T>::Parse(Text, Value) } -> std::same_as<bool>;
        }
    bool TryGetValue(const char* Section, const char* Key, T& Out) const
    {
        if (!File.HasValue(Section, Key)) return false;
        return TConfigValueParser<T>::Parse(File.GetValue(Section, Key), Out);
    }

    template <typename T>
        requires requires(const FString& Text, T& Value)
        {
            { TConfigValueParser<T>::Parse(Text, Value) } -> std::same_as<bool>;
        }
    T GetValue(const char* Section, const char* Key, const T& Default) const
    {
        T Value = Default;
        TryGetValue(Section, Key, Value);
        return Value;
    }

private:
    FConfigSystem() = default;
    FConfigFile File;
    FString LoadedPath;
    bool bLoaded = false;
};
