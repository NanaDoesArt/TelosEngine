#include "Engine/WorldPackage.h"

#include "Engine/Engine.h"
#include "GameFramework/World.h"
#include "Config/ConfigSystem.h"
#include "AssetManager.h"
#include "Core.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"
#include "Object/ObjectSerialization.h"
#include "Serialization.h"

#include <cstring>
#include <string>
#include <string_view>

namespace
{
    constexpr uint32_t WorldPackageTag = 0x50414D54u; // "TMAP"
    constexpr uint32_t WorldPackageVersion = 1u;
    constexpr uint64_t MaximumWorldPackageBytes = 1024ull * 1024ull * 1024ull;
    constexpr std::string_view ProjectPackageRoot = FAssetManager::ProjectContentPackagePath;

    bool SetError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Unknown world-package error.");
        return false;
    }

    void ClearError(FString* OutError)
    {
        if (OutError)
            OutError->Empty();
    }

    bool IsValidPathSegment(std::string_view Segment)
    {
        if (Segment.empty() || Segment == "." || Segment == ".." ||
            Segment.back() == '.' || Segment.back() == ' ')
            return false;

        for (const unsigned char Character : Segment)
        {
            if (Character == '\\' || Character == ':' || Character == '?' ||
                Character == '*' || Character == '"' || Character == '<' ||
                Character == '>' || Character == '|' || Character < 0x20u)
                return false;
        }

        std::string DeviceName(Segment);
        const std::size_t Extension = DeviceName.find('.');
        if (Extension != std::string::npos)
            DeviceName.resize(Extension);
        for (char& Character : DeviceName)
            if (Character >= 'a' && Character <= 'z')
                Character = static_cast<char>(Character - 'a' + 'A');

        const bool bNumberedCom =
            DeviceName.size() == 4 && DeviceName.compare(0, 3, "COM") == 0 &&
            DeviceName[3] >= '1' && DeviceName[3] <= '9';
        const bool bNumberedLpt =
            DeviceName.size() == 4 && DeviceName.compare(0, 3, "LPT") == 0 &&
            DeviceName[3] >= '1' && DeviceName[3] <= '9';
        return DeviceName != "CON" && DeviceName != "PRN" &&
            DeviceName != "AUX" && DeviceName != "NUL" &&
            DeviceName != "CONIN$" && DeviceName != "CONOUT$" &&
            !bNumberedCom && !bNumberedLpt;
    }

    bool ResolveWorldPackageFile(
        const FString& PackagePath,
        FString& OutContentDirectory,
        FString& OutFilePath,
        FString* OutError)
    {
        const std::string_view Path(
            PackagePath.CStr(), static_cast<std::size_t>(PackagePath.Len()));
        if (Path.size() <= ProjectPackageRoot.size() + 1 ||
            Path.substr(0, ProjectPackageRoot.size()) != ProjectPackageRoot ||
            Path[ProjectPackageRoot.size()] != '/' || Path.back() == '/')
        {
            return SetError(OutError,
                "World package paths must be beneath the project content namespace and include a map name.");
        }

        const std::string_view Relative =
            Path.substr(ProjectPackageRoot.size() + 1);
        FString ProjectDirectory = FConfigSystem::Get().GetProjectDirectory();
        if (ProjectDirectory.IsEmpty())
            return SetError(OutError, "The project directory is not configured.");

        OutContentDirectory = FPaths::Combine(ProjectDirectory, FString("Content"));
        FString FilePath = OutContentDirectory;

        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= Relative.size(); ++Index)
        {
            if (Index != Relative.size() && Relative[Index] != '/')
                continue;

            const std::string_view Segment =
                Relative.substr(SegmentStart, Index - SegmentStart);
            if (!IsValidPathSegment(Segment))
                return SetError(OutError,
                    "The world package path contains an invalid path segment.");

            FString Part(std::string(Segment).c_str());
            FilePath = FPaths::Combine(FilePath, Part);
            SegmentStart = Index + 1;
        }

        FilePath += ".tmap";
        if (!FFileSystem::ValidatePathWithinDirectory(
                OutContentDirectory, FilePath, OutError))
            return SetError(OutError,
                "The world package file path escapes Content or traverses a symbolic link.");

        OutFilePath = FilePath;
        return true;
    }

    bool FindWorldContext(
        const REngine& Engine,
        const RWorld& World,
        int32_t& OutContextIndex)
    {
        const TArray<FWorldContext>& Contexts = Engine.GetWorldContexts();
        for (int32_t Index = 0; Index < Contexts.Num(); ++Index)
        {
            if (Contexts[Index].World == &World)
            {
                OutContextIndex = Index;
                return true;
            }
        }
        OutContextIndex = -1;
        return false;
    }
}

bool FWorldPackageManager::SaveWorld(
    REngine& Engine,
    RWorld& World,
    const FString& PackagePath,
    FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry::Get().CheckGameThread("FWorldPackageManager::SaveWorld");

    int32_t ContextIndex = -1;
    if (World.GetOuter() != &Engine ||
        !FindWorldContext(Engine, World, ContextIndex))
        return SetError(OutError,
            "Only a live World owned and registered by this Engine can be saved.");

    const EWorldContextType ContextType =
        Engine.GetWorldContexts()[ContextIndex].Type;
    if (ContextType == EWorldContextType::PlayInEditor ||
        ContextType == EWorldContextType::Preview)
        return SetError(OutError,
            "PIE and Preview worlds cannot be saved as authored map packages.");

    FString ContentDirectory;
    FString FilePath;
    if (!ResolveWorldPackageFile(
            PackagePath, ContentDirectory, FilePath, OutError))
        return false;

    if (!FFileSystem::CreateDirectoryTree(
            FPaths::GetDirectoryName(FilePath), OutError) ||
        !FFileSystem::ValidatePathWithinDirectory(
            ContentDirectory, FilePath, OutError))
        return SetError(OutError,
            "The world package destination directory could not be prepared safely.");

    TArray<uint8_t> Bytes;
    FMemoryWriter Archive(Bytes);
    uint32_t Tag = WorldPackageTag;
    uint32_t Version = WorldPackageVersion;
    FString StoredPath = PackagePath;
    FString StoredClassPath = World.GetClass()->GetPath();
    Archive << Tag;
    Archive << Version;
    Archive << StoredPath;
    Archive << StoredClassPath;
    if (!Archive.IsError() && !SaveObjectGraph(Archive, &World))
        Archive.SetError();

    if (Archive.IsError())
        return SetError(OutError,
            "The World object graph could not be serialized. Every placed object and component must provide serializable authored state, and mesh/material assignments must reference saved assets or the engine primitive library.");

    if (Bytes.Num() <= 0 ||
        static_cast<uint64_t>(Bytes.Num()) > MaximumWorldPackageBytes)
        return SetError(OutError,
            "The serialized world package is empty or exceeds the supported size limit.");

    if (!FFileSystem::WriteFileAtomically(FilePath, Bytes, OutError))
        return SetError(OutError, "The world package could not be written atomically.");

    TELOS_LOG(LogCore, Info, "[WorldPackage] Saved '{}' to '{}'.",
        PackagePath.CStr(), FilePath.CStr());
    return true;
}

RWorld* FWorldPackageManager::LoadWorld(
    REngine& Engine,
    const FString& PackagePath,
    EWorldContextType Type,
    RGameInstance* InGameInstance,
    FString* OutError)
{
    ClearError(OutError);
    FObjectRegistry& Registry = FObjectRegistry::Get();
    Registry.CheckGameThread("FWorldPackageManager::LoadWorld");

    for (const FWorldContext& Context : Engine.GetWorldContexts())
    {
        if (Context.PackagePath == PackagePath && Context.World)
        {
            SetError(OutError,
                "This world package is already loaded. Loading another live instance requires world duplication with persistent-ID remapping.");
            return nullptr;
        }
    }

    FString ContentDirectory;
    FString FilePath;
    if (!ResolveWorldPackageFile(
            PackagePath, ContentDirectory, FilePath, OutError))
        return nullptr;

    if (!FFileSystem::ValidatePathWithinDirectory(
            ContentDirectory, FilePath, OutError))
        return nullptr;

    uint64_t FileSize = 0;
    TArray<uint8_t> Bytes;
    if (!FFileSystem::GetFileSize(FilePath, FileSize, OutError) ||
        FileSize == 0 || FileSize > MaximumWorldPackageBytes ||
        !FFileSystem::ReadFile(
            FilePath, Bytes, MaximumWorldPackageBytes, OutError))
    {
        SetError(OutError,
            "The world package is missing, unreadable, empty, or exceeds the supported size limit.");
        return nullptr;
    }

    FMemoryReader Archive(Bytes);
    uint32_t Tag = 0;
    uint32_t Version = 0;
    FString StoredPath;
    FString StoredClassPath;
    Archive << Tag;
    Archive << Version;
    Archive << StoredPath;
    Archive << StoredClassPath;

    const FClassInfo* WorldClass =
        Registry.FindClass(RWorld::StaticClassName());
    if (!WorldClass || Archive.IsError() ||
        Tag != WorldPackageTag || Version != WorldPackageVersion ||
        StoredPath != PackagePath || StoredClassPath != WorldClass->GetPath())
    {
        SetError(OutError,
            "The world package header is invalid, unsupported, or does not match its registered World class.");
        return nullptr;
    }

    RObject* RootObject = nullptr;
    const bool bLoaded = LoadObjectGraph(
        Archive, RootObject, &Engine, WorldClass, WorldClass);
    if (!bLoaded || Archive.IsError() || !Archive.IsAtEnd())
    {
        if (RootObject && Registry.IsRegisteredInstance(RootObject))
            Destroy(RootObject);
        SetError(OutError,
            "The world package object graph could not be restored cleanly.");
        return nullptr;
    }

    RWorld* World = Cast<RWorld>(RootObject);
    if (!World || World->GetOuter() != &Engine)
    {
        if (RootObject)
            Destroy(RootObject);
        SetError(OutError,
            "The restored object graph root is not a World owned by the requested Engine.");
        return nullptr;
    }

    if (!Engine.RegisterWorldContext(
            World, Type, InGameInstance, PackagePath, true))
    {
        Destroy(World);
        SetError(OutError,
            "The restored World could not initialize its runtime context or rebuild component state.");
        return nullptr;
    }

    TELOS_LOG(LogCore, Info, "[WorldPackage] Loaded '{}' from '{}'.",
        PackagePath.CStr(), FilePath.CStr());
    return World;
}
