#include "Misc/FileSystem.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace
{
    bool SetFileSystemError(FString* OutError, const char* Message)
    {
        if (OutError)
            *OutError = FString(Message ? Message : "Filesystem operation failed.");
        return false;
    }

    bool IsValidPath(const FString& Path, FString* OutError)
    {
        return !Path.IsEmpty() || SetFileSystemError(OutError, "The filesystem path is empty.");
    }

    bool ReadFileRange(
        const FString& Path,
        uint64_t Offset,
        uint64_t RequestedBytes,
        TArray<uint8_t>& OutBytes,
        FString* OutError)
    {
        if (!IsValidPath(Path, OutError))
            return false;
        if (RequestedBytes > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
            return SetFileSystemError(OutError, "The requested file range exceeds the supported size.");

        std::ifstream Input(Path.CStr(), std::ios::binary);
        if (!Input)
            return SetFileSystemError(OutError, "Could not open the file for reading.");

        Input.seekg(static_cast<std::streamoff>(Offset), std::ios::beg);
        if (!Input)
            return SetFileSystemError(OutError, "Could not seek to the requested file range.");

        TArray<uint8_t> Bytes;
        Bytes.SetNum(static_cast<int32_t>(RequestedBytes));
        if (RequestedBytes != 0)
        {
            Input.read(reinterpret_cast<char*>(Bytes.GetData()),
                static_cast<std::streamsize>(RequestedBytes));
            if (Input.gcount() != static_cast<std::streamsize>(RequestedBytes))
                return SetFileSystemError(OutError, "The file ended before the requested data was read.");
        }
        OutBytes = std::move(Bytes);
        return true;
    }
}

bool FFileSystem::CreateDirectoryTree(const FString& Directory, FString* OutError)
{
    if (!IsValidPath(Directory, OutError))
        return false;
    std::error_code Error;
    std::filesystem::create_directories(std::filesystem::path(Directory.CStr()), Error);
    if (Error)
        return SetFileSystemError(OutError, "Could not create the directory tree.");
    return IsDirectory(Directory) || SetFileSystemError(OutError, "The requested path is not a directory.");
}

bool FFileSystem::IsDirectory(const FString& Path)
{
    if (Path.IsEmpty())
        return false;
    std::error_code Error;
    const bool Result = std::filesystem::is_directory(std::filesystem::path(Path.CStr()), Error);
    return !Error && Result;
}

bool FFileSystem::IsRegularFile(const FString& Path)
{
    if (Path.IsEmpty())
        return false;
    std::error_code Error;
    const bool Result = std::filesystem::is_regular_file(std::filesystem::path(Path.CStr()), Error);
    return !Error && Result;
}

bool FFileSystem::GetCurrentDirectory(FString& OutDirectory, FString* OutError)
{
    OutDirectory.Empty();
    std::error_code Error;
    const std::filesystem::path Directory = std::filesystem::current_path(Error);
    if (Error)
        return SetFileSystemError(OutError, "Could not determine the current directory.");
    const std::string Value = Directory.string();
    OutDirectory = FString(Value.c_str());
    return true;
}

bool FFileSystem::GetTemporaryDirectory(FString& OutDirectory, FString* OutError)
{
    OutDirectory.Empty();
    std::error_code Error;
    const std::filesystem::path Directory = std::filesystem::temp_directory_path(Error);
    if (Error)
        return SetFileSystemError(OutError, "Could not determine the temporary directory.");
    const std::string Value = Directory.string();
    OutDirectory = FString(Value.c_str());
    return true;
}

bool FFileSystem::Exists(const FString& Path, bool& OutExists, FString* OutError)
{
    OutExists = false;
    if (!IsValidPath(Path, OutError))
        return false;
    std::error_code Error;
    OutExists = std::filesystem::exists(std::filesystem::path(Path.CStr()), Error);
    return !Error || SetFileSystemError(OutError, "Could not inspect the filesystem path.");
}

bool FFileSystem::GetFileSize(const FString& Path, uint64_t& OutSize, FString* OutError)
{
    OutSize = 0;
    if (!IsValidPath(Path, OutError))
        return false;
    std::error_code Error;
    OutSize = std::filesystem::file_size(std::filesystem::path(Path.CStr()), Error);
    return !Error || SetFileSystemError(OutError, "Could not read the file size.");
}

bool FFileSystem::GetCanonicalPath(const FString& Path, FString& OutCanonicalPath, FString* OutError)
{
    OutCanonicalPath.Empty();
    if (!IsValidPath(Path, OutError))
        return false;
    std::error_code Error;
    const std::filesystem::path Canonical =
        std::filesystem::weakly_canonical(std::filesystem::path(Path.CStr()), Error);
    if (Error)
        return SetFileSystemError(OutError, "Could not normalize the filesystem path.");
    const std::string Value = Canonical.string();
    OutCanonicalPath = FString(Value.c_str());
    return true;
}

bool FFileSystem::ReadFile(
    const FString& Path, TArray<uint8_t>& OutBytes, uint64_t MaximumBytes, FString* OutError)
{
    uint64_t Size = 0;
    if (!GetFileSize(Path, Size, OutError))
        return false;
    if (Size > MaximumBytes)
        return SetFileSystemError(OutError, "The file exceeds the supported size limit.");
    return ReadFileRange(Path, 0, Size, OutBytes, OutError);
}

bool FFileSystem::ReadFilePrefix(
    const FString& Path, TArray<uint8_t>& OutBytes, uint64_t MaximumBytes, FString* OutError)
{
    uint64_t Size = 0;
    if (!GetFileSize(Path, Size, OutError))
        return false;
    return ReadFileRange(Path, 0, std::min(Size, MaximumBytes), OutBytes, OutError);
}

bool FFileSystem::WriteFileAtomically(
    const FString& Path, const TArray<uint8_t>& Bytes, FString* OutError)
{
    if (!IsValidPath(Path, OutError))
        return false;
    const FString Parent = FString(std::filesystem::path(Path.CStr()).parent_path().string().c_str());
    if (!Parent.IsEmpty() && !CreateDirectoryTree(Parent, OutError))
        return false;

    std::filesystem::path Destination(Path.CStr());
    std::filesystem::path Temporary = Destination;
    Temporary += ".tmp";
    {
        std::ofstream Output(Temporary, std::ios::binary | std::ios::trunc);
        if (!Output)
            return SetFileSystemError(OutError, "Could not open the temporary file for writing.");
        if (Bytes.Num() > 0)
            Output.write(reinterpret_cast<const char*>(Bytes.GetData()),
                static_cast<std::streamsize>(Bytes.Num()));
        Output.flush();
        if (!Output)
        {
            Output.close();
            std::error_code CleanupError;
            std::filesystem::remove(Temporary, CleanupError);
            return SetFileSystemError(OutError, "Failed while writing the temporary file.");
        }
    }

#if defined(_WIN32)
    if (!MoveFileExW(Temporary.c_str(), Destination.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        std::error_code CleanupError;
        std::filesystem::remove(Temporary, CleanupError);
        return SetFileSystemError(OutError, "Could not atomically publish the file.");
    }
#else
    std::error_code Error;
    std::filesystem::rename(Temporary, Destination, Error);
    if (Error)
    {
        std::error_code CleanupError;
        std::filesystem::remove(Temporary, CleanupError);
        return SetFileSystemError(OutError, "Could not atomically publish the file.");
    }
#endif
    return true;
}

bool FFileSystem::RemoveFile(const FString& Path, FString* OutError)
{
    if (!IsValidPath(Path, OutError))
        return false;
    std::error_code Error;
    const std::filesystem::path FilePath(Path.CStr());
    const bool Removed = std::filesystem::remove(FilePath, Error);
    if (Error)
        return SetFileSystemError(OutError, "Could not remove the filesystem entry.");
    if (Removed)
        return true;

    const bool StillExists = std::filesystem::exists(FilePath, Error);
    if (Error)
        return SetFileSystemError(OutError, "Could not verify filesystem entry removal.");
    return !StillExists;
}

bool FFileSystem::RemoveDirectoryTree(const FString& Path, FString* OutError)
{
    if (!IsValidPath(Path, OutError))
        return false;
    std::error_code Error;
    std::filesystem::remove_all(std::filesystem::path(Path.CStr()), Error);
    return !Error || SetFileSystemError(OutError, "Could not remove the directory tree.");
}

bool FFileSystem::EnumerateFiles(
    const FString& Directory,
    const FString& Extension,
    TArray<FString>& OutFileNames,
    FString* OutError)
{
    OutFileNames.Empty();
    if (!IsDirectory(Directory))
        return SetFileSystemError(OutError, "The directory to enumerate is not accessible.");

    std::error_code Error;
    const std::filesystem::path Root(Directory.CStr());
    TArray<FString> Discovered;
    std::filesystem::directory_iterator It(Root, Error);
    const std::filesystem::directory_iterator End;
    for (; !Error && It != End; It.increment(Error))
    {
        if (!It->is_regular_file(Error))
        {
            if (Error)
                break;
            continue;
        }
        std::string FoundExtension = It->path().extension().string();
        if (!Extension.IsEmpty())
        {
            std::string ExpectedExtension(Extension.CStr(), static_cast<std::size_t>(Extension.Len()));
            for (char& Character : FoundExtension)
                if (Character >= 'A' && Character <= 'Z')
                    Character = static_cast<char>(Character - 'A' + 'a');
            for (char& Character : ExpectedExtension)
                if (Character >= 'A' && Character <= 'Z')
                    Character = static_cast<char>(Character - 'A' + 'a');
            if (FoundExtension != ExpectedExtension)
                continue;
        }
        const std::string Name = It->path().filename().string();
        Discovered.Add(FString(Name.c_str()));
    }
    if (Error)
        return SetFileSystemError(OutError, "Directory enumeration failed before completion.");

    OutFileNames = std::move(Discovered);
    return true;
}

bool FFileSystem::EnumerateFilesRecursively(
    const FString& RootDirectory,
    const FString& Extension,
    TArray<FString>& OutRelativePaths,
    FString* OutError)
{
    OutRelativePaths.Empty();
    if (!IsDirectory(RootDirectory))
        return SetFileSystemError(OutError, "The directory to enumerate is not accessible.");

    std::error_code Error;
    const std::filesystem::path Root =
        std::filesystem::weakly_canonical(std::filesystem::path(RootDirectory.CStr()), Error);
    if (Error)
        return SetFileSystemError(OutError, "Could not normalize the directory to enumerate.");

    TArray<FString> Discovered;
    std::filesystem::recursive_directory_iterator It(Root, Error);
    const std::filesystem::recursive_directory_iterator End;
    for (; !Error && It != End; It.increment(Error))
    {
        const std::filesystem::directory_entry& Entry = *It;
        const bool IsSymlink = Entry.is_symlink(Error);
        if (Error)
            break;
        if (IsSymlink)
        {
            if (Entry.is_directory(Error))
                It.disable_recursion_pending();
            if (Error)
                break;
            continue;
        }
        if (!Entry.is_regular_file(Error))
        {
            if (Error)
                break;
            continue;
        }
        if (!Extension.IsEmpty() && Entry.path().extension().string() != Extension.CStr())
            continue;

        const std::filesystem::path Relative = Entry.path().lexically_relative(Root);
        const std::string RelativeText = Relative.generic_string();
        if (RelativeText.empty() || RelativeText == ".." ||
            RelativeText.starts_with("../"))
            return SetFileSystemError(OutError, "Directory enumeration produced an invalid relative path.");
        Discovered.Add(FString(RelativeText.c_str()));
    }
    if (Error)
        return SetFileSystemError(OutError, "Directory enumeration failed before completion.");

    OutRelativePaths = std::move(Discovered);
    return true;
}
