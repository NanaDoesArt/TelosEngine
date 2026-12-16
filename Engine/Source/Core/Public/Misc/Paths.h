#pragma once

#include "CoreAPI.h"
#include "Containers/String.h"

// Platform-independent path operations. These helpers do not impose engine directory policy.
struct Core_API FPaths
{
    static FString Combine(const FString& A, const FString& B);
    static FString GetDirectoryName(const FString& Path);
    static FString GetAbsolutePath(const FString& Path);
    static bool FileExists(const FString& Path);
    static bool IsRegularFile(const FString& Path);
};
