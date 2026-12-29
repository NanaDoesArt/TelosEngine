#pragma once

#include "CoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"

#include <cstdint>

struct FContentPackageArchiveSummary
{
    FString Name;
    FString Type;
    int32_t EntryCount = 0;
};

struct FContentPackageResult
{
    TArray<FContentPackageArchiveSummary> Archives;
    int32_t EntryCount = 0;
};

// Builds immutable packaged content from a project's loose Content directory
// plus already-cooked shader artifacts. The output Content directory is cleaned
// and replaced with flat type-grouped .tpak archives, ContentManifest.json, and
// a preserved or emitted .tpackage descriptor. Loose cooked assets and .slang
// sources are never copied into packaged content.
class Core_API FContentPackageBuilder final
{
public:
    static bool Build(
        const FString& SourceContentDirectory,
        const FString& CookedShaderDirectory,
        const FString& OutputDirectory,
        const FString& ProjectName,
        const FString& PackagePath,
        FContentPackageResult* OutResult = nullptr,
        FString* OutError = nullptr);
};
