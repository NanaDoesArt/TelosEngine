#include "Misc/Paths.h"

#include <filesystem>
#include <system_error>

FString FPaths::Combine(const FString& A, const FString& B)
{
    if (A.IsEmpty())
    {
        return B;
    }
    if (B.IsEmpty())
    {
        return A;
    }

    const std::filesystem::path Combined =
        std::filesystem::path(A.CStr()) / std::filesystem::path(B.CStr());
    return FString(Combined.lexically_normal().string().c_str());
}

FString FPaths::GetDirectoryName(const FString& Path)
{
    if (Path.IsEmpty())
    {
        return {};
    }

    return FString(std::filesystem::path(Path.CStr()).parent_path().string().c_str());
}

FString FPaths::GetAbsolutePath(const FString& Path)
{
    if (Path.IsEmpty())
    {
        return {};
    }

    std::error_code Error;
    const std::filesystem::path Absolute =
        std::filesystem::absolute(std::filesystem::path(Path.CStr()), Error);
    return Error ? FString() : FString(Absolute.lexically_normal().string().c_str());
}

bool FPaths::FileExists(const FString& Path)
{
    if (Path.IsEmpty())
    {
        return false;
    }

    std::error_code Error;
    const bool Exists = std::filesystem::exists(std::filesystem::path(Path.CStr()), Error);
    return !Error && Exists;
}

bool FPaths::IsRegularFile(const FString& Path)
{
    if (Path.IsEmpty())
    {
        return false;
    }

    std::error_code Error;
    const bool IsFile = std::filesystem::is_regular_file(std::filesystem::path(Path.CStr()), Error);
    return !Error && IsFile;
}
