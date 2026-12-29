#include "Config/ConfigSystem.h"

#include "Object/Object.h"
#include "Templates/TypeName.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Misc/FileSystem.h"
#include "Logging/Log.h"
#include "Containers/Array.h"
#include "Templates/Function.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <format>
#include <string>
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
        TFunction<void()>& OutAssignment)
    {
        if (!Destination)
            return false;

        TValue Parsed{};
        if (!TConfigValueParser<TValue>::Parse(Text, Parsed))
            return false;

        TValue* Target = static_cast<TValue*>(Destination);
        OutAssignment = [Target, Parsed = eastl::move(Parsed)]() mutable
        {
            *Target = eastl::move(Parsed);
        };
        return true;
    }

    bool EqualsIgnoreCase(std::string_view Left, std::string_view Right)
    {
        // Config files often use friendly labels ("Direct3D 12") while reflected
        // enumerators use identifier tokens ("Direct3D12"). Ignore harmless separators.
        const auto IsSeparator = [](char Character)
        {
            return Character == ' ' || Character == '\t'
                || Character == '-' || Character == '_';
        };

        std::size_t LeftIndex = 0;
        std::size_t RightIndex = 0;
        for (;;)
        {
            while (LeftIndex < Left.size() && IsSeparator(Left[LeftIndex]))
                ++LeftIndex;
            while (RightIndex < Right.size() && IsSeparator(Right[RightIndex]))
                ++RightIndex;
            if (LeftIndex == Left.size() || RightIndex == Right.size())
                return LeftIndex == Left.size() && RightIndex == Right.size();

            char A = Left[LeftIndex++];
            char B = Right[RightIndex++];
            if (A >= 'A' && A <= 'Z') A = static_cast<char>(A - 'A' + 'a');
            if (B >= 'A' && B <= 'Z') B = static_cast<char>(B - 'A' + 'a');
            if (A != B)
                return false;
        }
    }

    template <typename TUnderlying>
    bool MakeEnumAssignment(
        const FString& Text,
        const FTypeInfo& Type,
        void* Destination,
        TFunction<void()>& OutAssignment,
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
        TFunction<void()>& OutAssignment,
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
            TELOS_CONFIG_ENUM_UNDERLYING(wchar_t)
            TELOS_CONFIG_ENUM_UNDERLYING(char8_t)
            TELOS_CONFIG_ENUM_UNDERLYING(char16_t)
            TELOS_CONFIG_ENUM_UNDERLYING(char32_t)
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
            UserConfigDirectory = FPaths::Combine(
                FPaths::Combine(FPaths::GetDirectoryName(Directory), FString("Saved")),
                FString("Config"));

            std::string ProjectArgument = FindArgument("--ProjectDir=");
            if (ProjectArgument.empty())
                ProjectArgument = FindArgument("-ProjectDir=");
            if (!ProjectArgument.empty())
                ProjectDirectory = FPaths::GetAbsolutePath(
                    FString(ProjectArgument.c_str()));
            else if (const char* Environment = std::getenv("TELOS_PROJECT_DIR");
                Environment && *Environment)
                ProjectDirectory = FPaths::GetAbsolutePath(FString(Environment));
            else
                ProjectDirectory = FPaths::GetDirectoryName(
                    FPlatformProcess::GetExecutablePath());

            if (ProjectDirectory.IsEmpty()
                || !FFileSystem::IsDirectory(ProjectDirectory))
            {
                SetError(OutError, "The selected project directory does not exist or is not a directory.");
                return false;
            }

            FString Candidate = ProjectDirectory;
            while (!Candidate.IsEmpty())
            {
                const FString CandidateEngineConfig = FPaths::Combine(
                    FPaths::Combine(Candidate, FString("Engine")), FString("Config"));
                if (FFileSystem::IsDirectory(CandidateEngineConfig))
                {
                    EngineDirectory = FPaths::GetDirectoryName(CandidateEngineConfig);
                    break;
                }

                const FString Parent = FPaths::GetDirectoryName(Candidate);
                if (Parent.IsEmpty() || Parent == Candidate)
                    break;
                Candidate = Parent;
            }
        }
        return bLoadedExplicit;
    }

    const FString ExecutablePath = FPlatformProcess::GetExecutablePath();
    if (ExecutablePath.IsEmpty())
    {
        SetError(OutError, "Could not determine the running executable path while locating configuration.");
        return false;
    }

    const FString ExecutableDirectory = FPaths::GetDirectoryName(ExecutablePath);
    if (ExecutableDirectory.IsEmpty())
    {
        SetError(OutError, "Could not determine the executable directory while locating configuration.");
        return false;
    }

    // A project override points at the source project directory. Without one,
    // the packaged project is identified by its own output directory: CMake
    // stages that project's Config/ beside its executable.
    FString ProjectDirectory;
    std::string ProjectArgument = FindArgument("--ProjectDir=");
    if (ProjectArgument.empty())
        ProjectArgument = FindArgument("-ProjectDir=");
    if (!ProjectArgument.empty())
        ProjectDirectory = FPaths::GetAbsolutePath(FString(ProjectArgument.c_str()));
    else if (const char* Environment = std::getenv("TELOS_PROJECT_DIR");
        Environment && *Environment)
        ProjectDirectory = FPaths::GetAbsolutePath(FString(Environment));
    else
        ProjectDirectory = ExecutableDirectory;

    if (ProjectDirectory.IsEmpty() || !FFileSystem::IsDirectory(ProjectDirectory))
    {
        SetError(OutError, std::format(
            "The selected project directory does not exist or is not a directory: {}",
            ProjectDirectory.CStr()));
        return false;
    }

    // Engine defaults are shared by projects. Locate Engine/Config by walking
    // upward from the selected project (or executable package) instead of
    // assuming a repository layout or a project named Game.
    FString EngineConfig;
    FString EngineDirectory;
    FString Candidate = ProjectDirectory;
    while (!Candidate.IsEmpty())
    {
        const FString CandidateEngineConfig = FPaths::Combine(
            FPaths::Combine(Candidate, FString("Engine")), FString("Config"));
        if (FFileSystem::IsDirectory(CandidateEngineConfig))
        {
            EngineConfig = CandidateEngineConfig;
            EngineDirectory = FPaths::GetDirectoryName(CandidateEngineConfig);
            break;
        }

        const FString Parent = FPaths::GetDirectoryName(Candidate);
        if (Parent.IsEmpty() || Parent == Candidate)
            break;
        Candidate = Parent;
    }

#if defined(_WIN32)
    const char* PlatformName = "Windows";
#elif defined(__APPLE__)
    const char* PlatformName = "Mac";
#elif defined(__ANDROID__)
    const char* PlatformName = "Android";
#else
    const char* PlatformName = "Linux";
#endif

    const FString ProjectConfig = FPaths::Combine(ProjectDirectory, FString("Config"));
    const FString UserConfig = FPaths::Combine(
        FPaths::Combine(ProjectDirectory, FString("Saved")), FString("Config"));
    const FString EnginePlatformConfig = EngineConfig.IsEmpty()
        ? FString()
        : FPaths::Combine(EngineConfig, FString(PlatformName));
    const FString ProjectPlatformConfig = FPaths::Combine(
        ProjectConfig, FString(PlatformName));

    // Priority: shared engine defaults, project defaults, platform overrides,
    // then user overrides. In a packaged run ProjectConfig is the Config/
    // directory staged next to this executable; --ProjectDir selects a source
    // project Config/ and Saved/Config/ instead.
    const FString Layers[] = {
        EngineConfig,
        ProjectConfig,
        EnginePlatformConfig,
        ProjectPlatformConfig,
        UserConfig
    };

    const FString SelectedProjectDirectory = ProjectDirectory;
    const bool bLoadedLayers = LoadFromLayeredDirectories(
        Layers, sizeof(Layers) / sizeof(Layers[0]), OutError, UserConfig);
    if (bLoadedLayers)
    {
        this->ProjectDirectory = SelectedProjectDirectory;
        this->EngineDirectory = EngineDirectory;
    }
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

    if (!FFileSystem::IsDirectory(Directory))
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
        const FString DefaultEnginePath = FPaths::Combine(Directory, FString("Engine.ini"));
        if (FFileSystem::IsRegularFile(DefaultEnginePath))
        {
            if (!LoadFromFile(DefaultEnginePath, OutError))
            {
                Reset();
                return false;
            }
        }
    }

    TArray<FString> FileNames;
    if (!FFileSystem::EnumerateFiles(Directory, FString(), FileNames, OutError))
    {
        SetError(OutError, std::format("Could not enumerate config directory '{}'.", Directory.CStr()));
        Reset();
        return false;
    }

    for (const FString& FileName : FileNames)
    {
        std::string Name(FileName.CStr(), static_cast<std::size_t>(FileName.Len()));
        const std::size_t Dot = Name.find_last_of('.');
        if (Dot == std::string::npos)
            continue;
        std::string Extension = Name.substr(Dot);
        for (char& Character : Extension)
            if (Character >= 'A' && Character <= 'Z')
                Character = static_cast<char>(Character - 'A' + 'a');
        if (Extension != ".ini")
            continue;

        Name.resize(Dot);
        const FString Category(Name.c_str());
        if (NormalizeCategory(Category) == "engine")
            continue;

        const FString FilePath = FPaths::Combine(Directory, FileName);
        if (!LoadCategoryFromFile(Category, FilePath, OutError))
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

        bool bExists = false;
        if (!FFileSystem::Exists(Directories[DirectoryIndex], bExists, OutError))
        {
            Reset();
            return false;
        }
        if (!bExists)
            continue;
        if (!FFileSystem::IsDirectory(Directories[DirectoryIndex]))
        {
            SetError(OutError, std::format(
                "Config layer is not a readable directory: '{}'.",
                Directories[DirectoryIndex].CStr()));
            Reset();
            return false;
        }

        TArray<FString> FileNames;
        if (!FFileSystem::EnumerateFiles(
                Directories[DirectoryIndex], FString(".ini"), FileNames, OutError))
        {
            SetError(OutError, std::format(
                "Could not enumerate config layer '{}'.", Directories[DirectoryIndex].CStr()));
            Reset();
            return false;
        }

        std::vector<std::string> SortedNames;
        SortedNames.reserve(static_cast<std::size_t>(FileNames.Num()));
        for (const FString& FileName : FileNames)
            SortedNames.emplace_back(FileName.CStr(), static_cast<std::size_t>(FileName.Len()));
        std::sort(SortedNames.begin(), SortedNames.end());

        FString CanonicalDirectory;
        FString CanonicalWritableDirectory;
        const bool bIsWritableLayer = !UserConfigDirectory.IsEmpty()
            && FFileSystem::GetCanonicalPath(Directories[DirectoryIndex], CanonicalDirectory)
            && FFileSystem::GetCanonicalPath(UserConfigDirectory, CanonicalWritableDirectory)
            && CanonicalDirectory == CanonicalWritableDirectory;

        for (const std::string& FileName : SortedNames)
        {
            const std::size_t Dot = FileName.find_last_of('.');
            if (Dot == std::string::npos)
                continue;
            std::string Name = FileName.substr(0, Dot);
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
            const FString FilePath = FPaths::Combine(
                Directories[DirectoryIndex], FString(FileName.c_str()));
            if (!LoadCategoryFromFile(Category, FilePath, OutError))
            {
                Reset();
                return false;
            }

            if (bIsWritableLayer)
            {
                FConfigFile UserLayer;
                if (!FConfigFile::LoadFromFile(FilePath, UserLayer, OutError))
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

    return true;
}

void FConfigSystem::Reset()
{
    File = FConfigFile{};
    CategoryFiles.Empty();
    UserCategoryFiles.Empty();
    LoadedPath.Empty();
    UserConfigDirectory.Empty();
    ProjectDirectory.Empty();
    EngineDirectory.Empty();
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
        TFunction<void()> Apply;
    };
    TArray<FPendingConfigWrite> PendingWrites;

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
                TFunction<void()> Assignment;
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
                {
                    FPendingConfigWrite Write;
                    Write.Apply = eastl::move(Assignment);
                    PendingWrites.Add(eastl::move(Write));
                }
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
