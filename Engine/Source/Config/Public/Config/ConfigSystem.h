#pragma once
#include "ConfigAPI.h"
#include "Config/ConfigFile.h"
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <concepts>
#include <limits>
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
        if constexpr (std::is_signed_v<T>)
        {
            int64_t Parsed = 0;
            const auto Result = std::from_chars(Begin, End, Parsed);
            if (Result.ec != std::errc{} || Result.ptr != End
                || Parsed < static_cast<int64_t>(std::numeric_limits<T>::min())
                || Parsed > static_cast<int64_t>(std::numeric_limits<T>::max()))
                return false;
            Out = static_cast<T>(Parsed);
        }
        else
        {
            uint64_t Parsed = 0;
            const auto Result = std::from_chars(Begin, End, Parsed);
            if (Result.ec != std::errc{} || Result.ptr != End
                || Parsed > static_cast<uint64_t>(std::numeric_limits<T>::max()))
                return false;
            Out = static_cast<T>(Parsed);
        }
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

class RObject;

class Config_API FConfigSystem
{
public:
    // The Config module owns this service's lifetime.
    static bool Create();
    static void Destroy();
    static FConfigSystem& Get();

    // Discover shared engine, project, platform, and user config layers.
    // By default the project's Config/ is staged beside the running executable;
    // --ProjectDir or TELOS_PROJECT_DIR selects a source project directory instead.
    // --EngineConfig remains an explicit single-file override for tools and compatibility.
    bool Initialize(int argc, char* argv[], FString* OutError = nullptr);
    bool LoadFromFile(const FString& Path, FString* OutError = nullptr);
    bool LoadFromDirectory(
        const FString& Directory,
        const FString& PrimaryConfigPath = FString(),
        FString* OutError = nullptr);
    // Directories are applied from lowest to highest priority. Files sharing a
    // category are merged, with later directories overriding earlier values.
    bool LoadFromLayeredDirectories(
        const FString* Directories, std::size_t DirectoryCount, FString* OutError = nullptr,
        const FString& WritableDirectory = FString());
    bool LoadCategoryFromFile(const FString& Category, const FString& Path, FString* OutError = nullptr);
    bool SaveCategoryToFile(const FString& Category, const FString& Path, FString* OutError = nullptr) const;
    bool SaveCategory(const FString& Category, FString* OutError = nullptr) const;
    const FString& GetUserConfigDirectory() const { return UserConfigDirectory; }
    const FString& GetProjectDirectory() const { return ProjectDirectory; }
    const FString& GetEngineDirectory() const { return EngineDirectory; }
    void SetString(const char* Category, const char* Section, const char* Key, const FString& Value);
    void Reset();

    // RCLASS(Config=Game) selects Config/Game.ini; each declaring type's canonical
    // reflected path is its INI section, and property names are keys. Transient wins
    // over Config. The explicit-file overload is provided for tools and tests.
    bool ApplyObjectConfig(RObject& Object, FString* OutError = nullptr) const;
    bool ApplyObjectConfig(
        RObject& Object,
        const FConfigFile& Source,
        const FString& Category,
        FString* OutError = nullptr) const;

    bool IsLoaded() const { return bLoaded; }
    const FString& GetLoadedPath() const { return LoadedPath; }
    bool HasValue(const char* Section, const char* Key) const { return File.HasValue(Section, Key); }
    bool HasValue(const char* Category, const char* Section, const char* Key) const;
    FString GetString(const char* Section, const char* Key, const FString& Default = FString()) const
    {
        return File.GetValue(Section, Key, Default);
    }
    FString GetString(
        const char* Category, const char* Section, const char* Key,
        const FString& Default = FString()) const;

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

    template <typename T>
        requires requires(const FString& Text, T& Value)
        {
            { TConfigValueParser<T>::Parse(Text, Value) } -> std::same_as<bool>;
        }
    bool TryGetValue(
        const char* Category, const char* Section, const char* Key, T& Out) const
    {
        const FConfigFile* Source = FindCategoryFile(FString(Category ? Category : ""));
        if (!Source || !Source->HasValue(Section, Key)) return false;
        return TConfigValueParser<T>::Parse(Source->GetValue(Section, Key), Out);
    }

    template <typename T>
        requires requires(const FString& Text, T& Value)
        {
            { TConfigValueParser<T>::Parse(Text, Value) } -> std::same_as<bool>;
        }
    T GetValue(
        const char* Category, const char* Section, const char* Key, const T& Default) const
    {
        T Value = Default;
        TryGetValue(Category, Section, Key, Value);
        return Value;
    }

private:
    const FConfigFile* FindCategoryFile(const FString& Category) const;

    FConfigSystem() = default;
    FConfigFile File;
    TMap<FString, FConfigFile> CategoryFiles;
    // Tracks only values explicitly changed by the user, never merged defaults.
    TMap<FString, FConfigFile> UserCategoryFiles;
    FString LoadedPath;
    FString UserConfigDirectory;
    FString ProjectDirectory;
    FString EngineDirectory;
    bool bLoaded = false;
};
