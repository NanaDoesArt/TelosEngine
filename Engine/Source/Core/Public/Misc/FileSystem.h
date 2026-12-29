#pragma once

#include "CoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"

// Platform-independent filesystem operations. Platform-specific APIs and native
// path handling are confined to Core's implementation.
struct Core_API FFileSystem
{
    static bool CreateDirectoryTree(const FString& Directory, FString* OutError = nullptr);
    static bool IsDirectory(const FString& Path);
    static bool IsRegularFile(const FString& Path);
    static bool GetWorkingDirectory(FString& OutDirectory, FString* OutError = nullptr);
    static bool GetTemporaryDirectory(FString& OutDirectory, FString* OutError = nullptr);
    static bool Exists(const FString& Path, bool& OutExists, FString* OutError = nullptr);
    static bool GetFileSize(const FString& Path, uint64_t& OutSize, FString* OutError = nullptr);
    static bool GetCanonicalPath(const FString& Path, FString& OutCanonicalPath, FString* OutError = nullptr);
    // Validates that a path is lexically beneath RootDirectory and that no
    // existing component between the root and target is a symbolic link.
    static bool ValidatePathWithinDirectory(
        const FString& RootDirectory,
        const FString& Path,
        FString* OutError = nullptr);
    static bool ReadFile(const FString& Path, TArray<uint8_t>& OutBytes, uint64_t MaximumBytes, FString* OutError = nullptr);
    static bool ReadFilePrefix(const FString& Path, TArray<uint8_t>& OutBytes, uint64_t MaximumBytes, FString* OutError = nullptr);
    // Reads an explicit byte range. The entire requested range must exist.
    static bool ReadFileRange(
        const FString& Path,
        uint64_t Offset,
        uint64_t RequestedBytes,
        TArray<uint8_t>& OutBytes,
        FString* OutError = nullptr);
    static bool WriteFileAtomically(const FString& Path, const TArray<uint8_t>& Bytes, FString* OutError = nullptr);
    static bool RemoveFile(const FString& Path, FString* OutError = nullptr);
    static bool RemoveDirectoryTree(const FString& Path, FString* OutError = nullptr);
    static bool EnumerateFiles(
        const FString& Directory,
        const FString& Extension,
        TArray<FString>& OutFileNames,
        FString* OutError = nullptr);

    // Returns normalized, root-relative paths for matching regular files.
    // Symlinks are not followed. Any enumeration error fails the whole operation.
    static bool EnumerateFilesRecursively(
        const FString& RootDirectory,
        const FString& Extension,
        TArray<FString>& OutRelativePaths,
        FString* OutError = nullptr);
};
