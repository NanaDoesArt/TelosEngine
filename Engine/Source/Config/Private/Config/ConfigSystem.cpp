#include "Config/ConfigSystem.h"

#include "Object/Object.h"
#include "Templates/TypeName.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Logging/Log.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
    FConfigSystem* GConfigSystem = nullptr;

    FString NormalizeCategory(const FString& Category)
    {
        std::string Value(Category.CStr(), static_cast<std::size_t>(Category.Len()));
        for (char& Character : Value)
        {
            if (Character >= 'A' && Character <= 'Z')
                Character = static_cast<char>(Character - 'A' + 'a');
        }
        return FString(Value.c_str());
    }

    void SetError(FString* OutError, const std::string& Message)
    {
        if (OutError)
            *OutError = FString(Message.c_str());
    }

    template <typename TValue>
    bool MakeValueAssignment(
        const FString& Text,
        void* Destination,
        std::function<void()>& OutAssignment)
    {
        if (!Destination)
            return false;

        TValue Parsed{};
        if (!TConfigValueParser<TValue>::Parse(Text, Parsed))
            return false;

        TValue* Target = static_cast<TValue*>(Destination);
        OutAssignment = [Target, Parsed = std::move(Parsed)]() mutable
        {
            *Target = std::move(Parsed);
        };
        return true;
    }

    bool EqualsIgnoreCase(std::string_view Left, std::string_view Right)
    {
        if (Left.size() != Right.size())
            return false;

        for (std::size_t Index = 0; Index < Left.size(); ++Index)
        {
            char A = Left[Index];
            char B = Right[Index];
            if (A >= 'A' && A <= 'Z') A = static_cast<char>(A - 'A' + 'a');
            if (B >= 'A' && B <= 'Z') B = static_cast<char>(B - 'A' + 'a');
            if (A != B)
                return false;
        }
        return true;
    }

    template <typename TUnderlying>
    bool MakeEnumAssignment(
        const FString& Text,
        const FTypeInfo& Type,
        void* Destination,
        std::function<void()>& OutAssignment,
        bool& bInvalidValue)
    {
        if (!Destination)
            return false;

        const std::string_view ConfigValue(Text.CStr(), static_cast<std::size_t>(Text.Len()));
        for (const FEnumValueInfo& EnumValue : Type.EnumValues)
        {
            const std::string_view EnumeratorName(
                EnumValue.Name.CStr(), static_cast<std::size_t>(EnumValue.Name.Len()));
            if (!EqualsIgnoreCase(ConfigValue, EnumeratorName))
                continue;

            TUnderlying Parsed{};
            if constexpr (std::is_signed_v<TUnderlying>)
                Parsed = static_cast<TUnderlying>(EnumValue.SignedValue);
            else
                Parsed = static_cast<TUnderlying>(EnumValue.ValueBits);

            OutAssignment = [Destination, Parsed]()
            {
                std::memcpy(Destination, &Parsed, sizeof(TUnderlying));
            };
            return true;
        }

        // Preserve compatibility with existing numeric enum values.
        TUnderlying Parsed{};
        if (TConfigValueParser<TUnderlying>::Parse(Text, Parsed))
        {
            bool bKnownValue = Type.EnumValues.IsEmpty();
            if constexpr (std::is_integral_v<TUnderlying>)
            {
                using TUnsigned = std::make_unsigned_t<TUnderlying>;
                const uint64_t ParsedBits =
                    static_cast<uint64_t>(static_cast<TUnsigned>(Parsed));
                for (const FEnumValueInfo& EnumValue : Type.EnumValues)
                {
                    if (EnumValue.ValueBits == ParsedBits)
                    {
                        bKnownValue = true;
                        break;
                    }
                }
            }

            if (bKnownValue)
            {
                OutAssignment = [Destination, Parsed]()
                {
                    std::memcpy(Destination, &Parsed, sizeof(TUnderlying));
                };
                return true;
            }
        }

        bInvalidValue = true;
        return true;
    }

    bool MakeConfigAssignment(
        const FString& Text,
        const FTypeInfo& Type,
        void* Destination,
        std::function<void()>& OutAssignment,
        bool& bInvalidEnumValue)
    {
        if (Type.Name == QualifiedTypeName<FString>())
            return MakeValueAssignment<FString>(Text, Destination, OutAssignment);

        if (Type.Kind == ETypeKind::Enum)
        {
#define TELOS_CONFIG_ENUM_UNDERLYING(UnderlyingType) \
            if (Type.EnumUnderlyingTypeName == QualifiedTypeName<UnderlyingType>()) \
                return MakeEnumAssignment<UnderlyingType>(Text, Type, Destination, OutAssignment, bInvalidEnumValue);

            TELOS_CONFIG_ENUM_UNDERLYING(char)
            TELOS_CONFIG_ENUM_UNDERLYING(signed char)
            TELOS_CONFIG_ENUM_UNDERLYING(unsigned char)
            TELOS_CONFIG_ENUM_UNDERLYING(short)
            TELOS_CONFIG_ENUM_UNDERLYING(unsigned short)
            TELOS_CONFIG_ENUM_UNDERLYING(int)
            TELOS_CONFIG_ENUM_UNDERLYING(unsigned int)
            TELOS_CONFIG_ENUM_UNDERLYING(long)
            TELOS_CONFIG_ENUM_UNDERLYING(unsigned long)
            TELOS_CONFIG_ENUM_UNDERLYING(long long)
            TELOS_CONFIG_ENUM_UNDERLYING(unsigned long long)

#undef TELOS_CONFIG_ENUM_UNDERLYING
            return false;
        }

        if (Type.Kind != ETypeKind::Primitive)
            return false;

#define TELOS_CONFIG_PRIMITIVE(ValueType) \
        if (Type.Name == QualifiedTypeName<ValueType>()) \
            return MakeValueAssignment<ValueType>(Text, Destination, OutAssignment);

        TELOS_CONFIG_PRIMITIVE(bool)
        TELOS_CONFIG_PRIMITIVE(char)
        TELOS_CONFIG_PRIMITIVE(signed char)
        TELOS_CONFIG_PRIMITIVE(unsigned char)
        TELOS_CONFIG_PRIMITIVE(short)
        TELOS_CONFIG_PRIMITIVE(unsigned short)
        TELOS_CONFIG_PRIMITIVE(int)
        TELOS_CONFIG_PRIMITIVE(unsigned int)
        TELOS_CONFIG_PRIMITIVE(long)
        TELOS_CONFIG_PRIMITIVE(unsigned long)
        TELOS_CONFIG_PRIMITIVE(long long)
        TELOS_CONFIG_PRIMITIVE(unsigned long long)
        TELOS_CONFIG_PRIMITIVE(float)
        TELOS_CONFIG_PRIMITIVE(double)

#undef TELOS_CONFIG_PRIMITIVE
        return false;
    }
}

bool FConfigSystem::Create()
{
    if (GConfigSystem)
        return false;

    GConfigSystem = new FConfigSystem();
    return GConfigSystem != nullptr;
}

void FConfigSystem::Destroy()
{
    delete GConfigSystem;
    GConfigSystem = nullptr;
}

FConfigSystem& FConfigSystem::Get()
{
    assert(GConfigSystem && "FConfigSystem::Get() called outside the Config module lifetime.");
    if (!GConfigSystem)
        std::abort();
    return *GConfigSystem;
}

bool FConfigSystem::Initialize(int argc, char* argv[], FString* OutError)
{
    Reset();
    if (OutError)
        OutError->Empty();

    auto FindArgument = [argc, argv](const char* Prefix) -> std::string
    {
        const std::string PrefixText(Prefix ? Prefix : "");
        for (int Index = 1; Index < argc; ++Index)
        {
            if (!argv || !argv[Index])
                continue;

            const std::string Argument(argv[Index]);
            if (Argument.size() >= PrefixText.size() &&
                Argument.compare(0, PrefixText.size(), PrefixText) == 0)
            {
                return Argument.substr(PrefixText.size());
            }
        }
        return {};
    };

    std::string ExplicitPath = FindArgument("--EngineConfig=");
    if (ExplicitPath.empty())
        ExplicitPath = FindArgument("-EngineConfig=");
    if (ExplicitPath.empty())
    {
        if (const char* Environment = std::getenv("TELOS_ENGINE_CONFIG"))
            ExplicitPath = Environment;
    }

    if (!ExplicitPath.empty())
    {
        const FString AbsolutePath = FPaths::GetAbsolutePath(FString(ExplicitPath.c_str()));
        if (AbsolutePath.IsEmpty() || !FPaths::IsRegularFile(AbsolutePath))
        {
            SetError(OutError, std::format(
                "Explicit engine config file does not exist or is not a regular file: {}",
                ExplicitPath));
            return false;
        }

        const FString Directory = FPaths::GetDirectoryName(AbsolutePath);
        const bool bLoadedExplicit = LoadFromDirectory(Directory, AbsolutePath, OutError);
        if (bLoadedExplicit)
        {
            const std::filesystem::path UserDirectory =
                std::filesystem::path(Directory.CStr()).parent_path() / "Saved" / "Config";
            UserConfigDirectory = FString(UserDirectory.string().c_str());
        }
        return bLoadedExplicit;
    }

    const FString ExecutablePath = FPlatformProcess::GetExecutablePath();
    if (ExecutablePath.IsEmpty())
    {
        SetError(OutError, "Could not determine the running executable path while locating configuration.");
        return false;
    }

    std::error_code Error;
    std::filesystem::path ProjectDirectory;
    std::string ProjectArgument = FindArgument("--ProjectDir=");
    if (ProjectArgument.empty())
        ProjectArgument = FindArgument("-ProjectDir=");
    if (!ProjectArgument.empty())
        ProjectDirectory = std::filesystem::path(ProjectArgument);
    else if (const char* Environment = std::getenv("TELOS_PROJECT_DIR"))
        ProjectDirectory = std::filesystem::path(Environment);
    else
    {
        const std::filesystem::path WorkingDirectory = std::filesystem::current_path(Error);
        if (!Error)
        {
            auto FindProjectRoot = [](std::filesystem::path Candidate) -> std::filesystem::path
            {
                while (!Candidate.empty())
                {
                    std::error_code ProbeError;
                    const bool bHasEngineConfig =
                        std::filesystem::is_directory(Candidate / "Engine" / "Config", ProbeError) &&
                        !ProbeError;
                    ProbeError.clear();
                    const bool bHasGameConfig =
                        std::filesystem::is_directory(Candidate / "Game" / "Config", ProbeError) &&
                        !ProbeError;
                    ProbeError.clear();
                    const bool bHasProjectConfig =
                        std::filesystem::is_directory(Candidate / "Config", ProbeError) &&
                        !ProbeError;
                    if (bHasEngineConfig && (bHasGameConfig || bHasProjectConfig))
                        return Candidate;

                    const std::filesystem::path Parent = Candidate.parent_path();
                    if (Parent == Candidate)
                        break;
                    Candidate = Parent;
                }
                return {};
            };

            ProjectDirectory = FindProjectRoot(WorkingDirectory);
            if (ProjectDirectory.empty())
                ProjectDirectory = FindProjectRoot(
                    std::filesystem::path(FPaths::GetDirectoryName(ExecutablePath).CStr()));
            if (ProjectDirectory.empty())
                ProjectDirectory = WorkingDirectory;
        }
    }
    if (Error || ProjectDirectory.empty())
    {
        SetError(OutError, "Could not determine the project directory for configuration discovery.");
        return false;
    }

    // The repository layout uses Game/ as its sample project root. A real project
    // launched from its own root simply uses that directory directly.
    if (std::filesystem::is_directory(ProjectDirectory / "Game" / "Config", Error) && !Error)
        ProjectDirectory /= "Game";
    Error.clear();

    std::filesystem::path EngineDirectory = ProjectDirectory / "Engine";
    if (!std::filesystem::is_directory(EngineDirectory / "Config", Error) || Error)
        EngineDirectory = ProjectDirectory.parent_path() / "Engine";
    Error.clear();

#if defined(_WIN32)
    const char* PlatformName = "Windows";
#elif defined(__APPLE__)
    const char* PlatformName = "Mac";
#elif defined(__ANDROID__)
    const char* PlatformName = "Android";
#else
    const char* PlatformName = "Linux";
#endif

    const std::filesystem::path EngineConfig = EngineDirectory / "Config";
    const std::filesystem::path ProjectConfig = ProjectDirectory / "Config";
    const std::filesystem::path UserConfig = ProjectDirectory / "Saved" / "Config";
    const std::filesystem::path EnginePlatformConfig = EngineConfig / PlatformName;
    const std::filesystem::path ProjectPlatformConfig = ProjectConfig / PlatformName;

    const FString Layers[] = {
        FString(EngineConfig.string().c_str()),
        FString(ProjectConfig.string().c_str()),
        FString(EnginePlatformConfig.string().c_str()),
        FString(ProjectPlatformConfig.string().c_str()),
        FString(UserConfig.string().c_str())
    };
    // If no source directories exist, keep built-in defaults. Packaged Config/
    // next to the executable remains a compatibility fallback for deployed builds.
    bool bFoundLayer = false;
    for (const FString& Layer : Layers)
        if (std::filesystem::is_directory(std::filesystem::path(Layer.CStr()), Error) && !Error)
            bFoundLayer = true;
    if (!bFoundLayer)
    {
        const FString PackagedConfig = FPaths::Combine(
            FPaths::GetDirectoryName(ExecutablePath), FString("Config"));
        if (std::filesystem::is_directory(std::filesystem::path(PackagedConfig.CStr()), Error) && !Error)
        {
            const bool bLoadedPackaged = LoadFromDirectory(PackagedConfig, FString(), OutError);
            if (bLoadedPackaged)
            {
                const std::filesystem::path PackagedUserConfig =
                    std::filesystem::path(FPaths::GetDirectoryName(ExecutablePath).CStr()) / "Saved" / "Config";
                UserConfigDirectory = FString(PackagedUserConfig.string().c_str());
            }
            return bLoadedPackaged;
        }
        return true;
    }

    const bool bLoadedLayers =
        LoadFromLayeredDirectories(
            Layers, sizeof(Layers) / sizeof(Layers[0]), OutError,
            FString(UserConfig.string().c_str()));
    if (bLoadedLayers)
        UserConfigDirectory = FString(UserConfig.string().c_str());
    return bLoadedLayers;
}

bool FConfigSystem::LoadFromFile(const FString& Path, FString* OutError)
{
    Reset();

    FConfigFile Loaded;
    if (!FConfigFile::LoadFromFile(Path, Loaded, OutError))
        return false;

    File = std::move(Loaded);
    LoadedPath = Path;
    CategoryFiles.Add(NormalizeCategory(FString("Engine")), File);
    bLoaded = true;
    return true;
}

bool FConfigSystem::LoadCategoryFromFile(
    const FString& Category,
    const FString& Path,
    FString* OutError)
{
    if (OutError)
        OutError->Empty();

    const FString Key = NormalizeCategory(Category);
    if (Key.IsEmpty())
    {
        SetError(OutError, "Config category is empty.");
        return false;
    }

    FConfigFile Loaded;
    if (!FConfigFile::LoadFromFile(Path, Loaded, OutError))
        return false;

    FConfigFile* Existing = CategoryFiles.Find(Key);
    if (Existing)
        Existing->MergeFrom(Loaded);
    else
        CategoryFiles.Add(Key, std::move(Loaded));

    if (Key == "engine")
    {
        const FConfigFile* Merged = CategoryFiles.Find(Key);
        if (Merged)
            File = *Merged;
        LoadedPath = Path;
    }

    bLoaded = true;
    return true;
}

bool FConfigSystem::LoadFromDirectory(
    const FString& Directory,
    const FString& PrimaryConfigPath,
    FString* OutError)
{
    Reset();
    if (OutError)
        OutError->Empty();

    if (Directory.IsEmpty())
    {
        SetError(OutError, "Config directory is empty.");
        return false;
    }

    const std::filesystem::path DirectoryPath(Directory.CStr());
    std::error_code Error;
    if (!std::filesystem::is_directory(DirectoryPath, Error) || Error)
    {
        SetError(OutError, std::format("Config directory does not exist: {}", Directory.CStr()));
        return false;
    }

    if (!PrimaryConfigPath.IsEmpty())
    {
        if (!LoadFromFile(PrimaryConfigPath, OutError))
        {
            Reset();
            return false;
        }
    }
    else
    {
        const std::filesystem::path DefaultEnginePath = DirectoryPath / "Engine.ini";
        if (std::filesystem::is_regular_file(DefaultEnginePath, Error) && !Error)
        {
            if (!LoadFromFile(FString(DefaultEnginePath.string().c_str()), OutError))
            {
                Reset();
                return false;
            }
        }
        Error.clear();
    }

    std::filesystem::directory_iterator Iterator(DirectoryPath, Error);
    if (Error)
    {
        SetError(OutError, std::format("Could not enumerate config directory '{}'.", Directory.CStr()));
        Reset();
        return false;
    }

    for (const std::filesystem::directory_entry& Entry : Iterator)
    {
        if (!Entry.is_regular_file(Error) || Error)
        {
            Error.clear();
            continue;
        }

        std::string Extension = Entry.path().extension().string();
        for (char& Character : Extension)
        {
            if (Character >= 'A' && Character <= 'Z')
                Character = static_cast<char>(Character - 'A' + 'a');
        }
        if (Extension != ".ini")
            continue;

        const FString Category(Entry.path().stem().string().c_str());
        if (NormalizeCategory(Category) == "engine")
            continue;

        if (!LoadCategoryFromFile(Category, FString(Entry.path().string().c_str()), OutError))
        {
            Reset();
            return false;
        }
    }

    return true;
}

bool FConfigSystem::SaveCategoryToFile(
    const FString& Category, const FString& Path, FString* OutError) const
{
    if (OutError)
        OutError->Empty();

    const FConfigFile* Source = FindCategoryFile(Category);
    if (!Source)
    {
        SetError(OutError, std::format("Config category '{}' has not been loaded.", Category.CStr()));
        return false;
    }
    return Source->SaveToFile(Path, OutError);
}

bool FConfigSystem::SaveCategory(const FString& Category, FString* OutError) const
{
    if (UserConfigDirectory.IsEmpty())
    {
        SetError(OutError, "User config directory has not been initialized.");
        return false;
    }

    const FConfigFile* UserSource = UserCategoryFiles.Find(NormalizeCategory(Category));
    if (!UserSource)
    {
        if (OutError)
            OutError->Empty();
        return true;
    }

    const FString FileName = FString((std::string(Category.CStr()) + ".ini").c_str());
    const FString Path = FPaths::Combine(UserConfigDirectory, FileName);
    return UserSource->SaveToFile(Path, OutError);
}

void FConfigSystem::SetString(
    const char* Category, const char* Section, const char* Key, const FString& Value)
{
    const FString Normalized = NormalizeCategory(FString(Category ? Category : ""));
    if (Normalized.IsEmpty() || !Key || !*Key)
        return;

    FConfigFile* Source = CategoryFiles.Find(Normalized);
    if (!Source)
    {
        CategoryFiles.Add(Normalized, FConfigFile{});
        Source = CategoryFiles.Find(Normalized);
    }
    if (!Source)
        return;

    Source->SetValue(Section, Key, Value);

    FConfigFile* UserSource = UserCategoryFiles.Find(Normalized);
    if (!UserSource)
    {
        UserCategoryFiles.Add(Normalized, FConfigFile{});
        UserSource = UserCategoryFiles.Find(Normalized);
    }
    if (UserSource)
        UserSource->SetValue(Section, Key, Value);

    if (Normalized == "engine")
        File = *Source;
    bLoaded = true;
}

bool FConfigSystem::LoadFromLayeredDirectories(
    const FString* Directories, std::size_t DirectoryCount, FString* OutError,
    const FString& WritableDirectory)
{
    Reset();
    if (OutError)
        OutError->Empty();
    UserConfigDirectory = WritableDirectory;
    if (DirectoryCount > 0 && !Directories)
    {
        SetError(OutError, "Config directory list is null.");
        return false;
    }

    for (std::size_t DirectoryIndex = 0; DirectoryIndex < DirectoryCount; ++DirectoryIndex)
    {
        if (Directories[DirectoryIndex].IsEmpty())
            continue;

        const std::filesystem::path DirectoryPath(Directories[DirectoryIndex].CStr());
        std::error_code Error;
        if (!std::filesystem::exists(DirectoryPath, Error) && !Error)
            continue;
        if (Error || !std::filesystem::is_directory(DirectoryPath, Error) || Error)
        {
            SetError(OutError, std::format(
                "Config layer is not a readable directory: '{}'.",
                Directories[DirectoryIndex].CStr()));
            Reset();
            return false;
        }

        std::vector<std::filesystem::path> Files;
        std::filesystem::directory_iterator Iterator(DirectoryPath, Error);
        const std::filesystem::directory_iterator End;
        for (; !Error && Iterator != End; Iterator.increment(Error))
        {
            if (Iterator->is_regular_file(Error) && !Error)
            {
                std::string Extension = Iterator->path().extension().string();
                for (char& Character : Extension)
                    if (Character >= 'A' && Character <= 'Z')
                        Character = static_cast<char>(Character - 'A' + 'a');
                if (Extension == ".ini")
                    Files.push_back(Iterator->path());
            }
            if (Error)
                break;
        }
        if (Error)
        {
            SetError(OutError, std::format(
                "Could not enumerate config layer '{}'.", Directories[DirectoryIndex].CStr()));
            Reset();
            return false;
        }

        std::sort(Files.begin(), Files.end());
        for (const std::filesystem::path& FilePath : Files)
        {
            std::string Name = FilePath.stem().string();
            // BaseEngine.ini, DefaultEngine.ini, WindowsEngine.ini and
            // LinuxEngine.ini all contribute to the Engine category.
            const char* Prefixes[] = { "Base", "Default", "Windows", "Linux", "Mac", "Android" };
            for (const char* Prefix : Prefixes)
            {
                const std::size_t PrefixLength = std::strlen(Prefix);
                if (Name.size() > PrefixLength &&
                    Name.compare(0, PrefixLength, Prefix) == 0)
                {
                    Name.erase(0, PrefixLength);
                    break;
                }
            }

            if (Name.empty())
                continue;
            const FString Category(Name.c_str());
            if (!LoadCategoryFromFile(
                Category, FString(FilePath.string().c_str()), OutError))
            {
                Reset();
                return false;
            }

            if (!UserConfigDirectory.IsEmpty())
            {
                std::error_code UserPathError;
                const auto CurrentDirectory = std::filesystem::weakly_canonical(DirectoryPath, UserPathError);
                const auto WritablePath = std::filesystem::weakly_canonical(
                    std::filesystem::path(UserConfigDirectory.CStr()), UserPathError);
                if (!UserPathError && CurrentDirectory == WritablePath)
                {
                    FConfigFile UserLayer;
                    if (!FConfigFile::LoadFromFile(
                        FString(FilePath.string().c_str()), UserLayer, OutError))
                    {
                        Reset();
                        return false;
                    }
                    FConfigFile* ExistingUser = UserCategoryFiles.Find(NormalizeCategory(Category));
                    if (ExistingUser)
                        ExistingUser->MergeFrom(UserLayer);
                    else
                        UserCategoryFiles.Add(NormalizeCategory(Category), std::move(UserLayer));
                }
            }
        }
    }

    return true;
}

void FConfigSystem::Reset()
{
    File = FConfigFile{};
    CategoryFiles.Empty();
    UserCategoryFiles.Empty();
    LoadedPath.Empty();
    UserConfigDirectory.Empty();
    bLoaded = false;
}

const FConfigFile* FConfigSystem::FindCategoryFile(const FString& Category) const
{
    return CategoryFiles.Find(NormalizeCategory(Category));
}

bool FConfigSystem::HasValue(
    const char* Category, const char* Section, const char* Key) const
{
    const FConfigFile* Source = FindCategoryFile(FString(Category ? Category : ""));
    return Source && Source->HasValue(Section, Key);
}

FString FConfigSystem::GetString(
    const char* Category, const char* Section, const char* Key, const FString& Default) const
{
    const FConfigFile* Source = FindCategoryFile(FString(Category ? Category : ""));
    return Source ? Source->GetValue(Section, Key, Default) : Default;
}

bool FConfigSystem::ApplyObjectConfig(RObject& Object, FString* OutError) const
{
    if (OutError)
        OutError->Empty();

    const FClassInfo* RuntimeClass = Object.GetClass();
    if (!RuntimeClass)
    {
        SetError(OutError, "Cannot apply config to an object without registered class metadata.");
        return false;
    }

    const FString* Category = nullptr;
    for (const FClassInfo* Current = RuntimeClass; Current; Current = Current->SuperClass)
    {
        if (const FString* Declared = Current->GetTypeInfo()->Metadata.Find("Config"))
        {
            if (Declared->IsEmpty())
            {
                SetError(OutError, std::format(
                    "Class '{}' declares Config metadata without a category.",
                    Current->GetPath().CStr()));
                return false;
            }
            Category = Declared;
            break;
        }
    }

    if (!Category)
        return true;

    const FConfigFile* Source = FindCategoryFile(*Category);
    if (!Source)
        return true;

    return ApplyObjectConfig(Object, *Source, *Category, OutError);
}

bool FConfigSystem::ApplyObjectConfig(
    RObject& Object,
    const FConfigFile& Source,
    const FString& Category,
    FString* OutError) const
{
    if (OutError)
        OutError->Empty();

    const FClassInfo* RuntimeClass = Object.GetClass();
    if (!RuntimeClass)
    {
        SetError(OutError, "Cannot apply config to an object without registered class metadata.");
        return false;
    }

    if (RuntimeClass->GetTypeInfo()->Metadata.Has("Transient"))
        return true;

    const FString* DeclaredCategory = nullptr;
    for (const FClassInfo* Current = RuntimeClass; Current; Current = Current->SuperClass)
    {
        if (const FString* Found = Current->GetTypeInfo()->Metadata.Find("Config"))
        {
            DeclaredCategory = Found;
            break;
        }
    }

    if (!DeclaredCategory)
        return true;
    if (DeclaredCategory->IsEmpty())
    {
        SetError(OutError, std::format(
            "Class '{}' declares Config metadata without a category.",
            RuntimeClass->GetPath().CStr()));
        return false;
    }
    if (NormalizeCategory(*DeclaredCategory) != NormalizeCategory(Category))
        return true;

    struct FPendingConfigWrite
    {
        std::function<void()> Apply;
    };
    std::vector<FPendingConfigWrite> PendingWrites;

    void* CurrentAddress = Object.GetReflectionAddress();
    for (const FClassInfo* Current = RuntimeClass; Current; Current = Current->SuperClass)
    {
        const FTypeInfo* Type = Current->GetTypeInfo();
        if (!Type || !CurrentAddress)
        {
            SetError(OutError, "The reflected object inheritance chain has an invalid address.");
            return false;
        }

        if (!Type->Metadata.Has("Transient"))
        {
            for (const FPropertyInfo& Property : Type->Properties)
            {
                if (!Property.Metadata.Has("Config") || Property.Metadata.Has("Transient"))
                    continue;

                if (!Source.HasValue(Type->Path.CStr(), Property.Name.CStr()))
                    continue;

                if (!Property.Type || !Property.GetMutable ||
                    Property.Reference != EPropertyReference::None ||
                    Property.Array.IsArray() || Property.Map.IsMap())
                {
                    SetError(OutError, std::format(
                        "Config property '{}.{}' has an unsupported or read-only reflected type.",
                        Type->Path.CStr(), Property.Name.CStr()));
                    return false;
                }

                void* Destination = Property.GetMutable(CurrentAddress);
                std::function<void()> Assignment;
                bool bInvalidEnumValue = false;
                const FString Value = Source.GetValue(Type->Path.CStr(), Property.Name.CStr());
                if (!MakeConfigAssignment(
                        Value, *Property.Type, Destination, Assignment, bInvalidEnumValue))
                {
                    SetError(OutError, std::format(
                        "Could not parse config value for '{}.{}' as '{}'.",
                        Type->Path.CStr(), Property.Name.CStr(), Property.Type->Name.CStr()));
                    return false;
                }

                if (bInvalidEnumValue)
                {
                    TELOS_LOG(
                        LogCore,
                        Warning,
                        "[Config] Invalid value '{}' for enum property '{}.{}'. "
                        "Keeping its declared default.",
                        Value.CStr(),
                        Type->Path.CStr(),
                        Property.Name.CStr());
                    continue;
                }

                if (Assignment)
                    PendingWrites.push_back({std::move(Assignment)});
            }
        }

        if (Current->SuperClass)
        {
            CurrentAddress = Current->GetSuperAddress(CurrentAddress);
            if (!CurrentAddress)
            {
                SetError(OutError, std::format(
                    "Could not adjust '{}' to its reflected base class '{}'.",
                    Type->Path.CStr(), Current->SuperClass->GetPath().CStr()));
                return false;
            }
        }
    }

    for (FPendingConfigWrite& Write : PendingWrites)
        Write.Apply();

    return true;
}
