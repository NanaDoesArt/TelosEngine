#include "Surface/EngineSurfaceResourceProvider.h"

#include "AssetManager.h"
#include "Config/ConfigSystem.h"
#include "Async/ThreadContext.h"
#include "Engine/Texture2D.h"
#include "Misc/ContentStore.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"
#include "SurfaceCoreLimits.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace
{
    constexpr uint64_t MaxSurfaceFileBytes = 64ull * 1024ull * 1024ull;
    constexpr uint32_t MaxSurfaceTextureDimension = std::numeric_limits<uint16_t>::max();


    bool NormalizeEngineContentPath(const FString& Source, std::string& OutPath)
    {
        OutPath.assign(Source.CStr(), static_cast<std::size_t>(Source.Len()));
        std::replace(OutPath.begin(), OutPath.end(), '\\\\', '/');
        constexpr std::string_view AbsolutePrefix = "/Engine/";
        constexpr std::string_view RelativePrefix = "Engine/";
        if (OutPath.compare(0, AbsolutePrefix.size(), AbsolutePrefix) == 0)
            OutPath.erase(0, AbsolutePrefix.size());
        else if (OutPath.compare(0, RelativePrefix.size(), RelativePrefix) == 0)
            OutPath.erase(0, RelativePrefix.size());
        else
            return false;

        if (OutPath.empty() || OutPath.find(':') != std::string::npos)
            return false;

        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= OutPath.size(); ++Index)
        {
            if (Index != OutPath.size() && OutPath[Index] != '/')
                continue;
            const std::string_view Segment(
                OutPath.data() + SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return false;
            SegmentStart = Index + 1;
        }
        return true;
    }

    bool NormalizePackageRelativePath(const FString& Source, std::string& OutPath)
    {
        OutPath.assign(Source.CStr(), static_cast<std::size_t>(Source.Len()));
        std::replace(OutPath.begin(), OutPath.end(), '\\', '/');
        if (OutPath.empty() || OutPath.find(':') != std::string::npos)
            return false;

        constexpr std::string_view ProjectPrefix = "/Project/";
        constexpr std::string_view RelativeProjectPrefix = "Project/";
        if (OutPath.compare(0, ProjectPrefix.size(), ProjectPrefix) == 0)
        {
            OutPath.erase(0, ProjectPrefix.size());
        }
        else if (OutPath.compare(0, RelativeProjectPrefix.size(), RelativeProjectPrefix) == 0)
        {
            // RmlUi normalizes absolute resource URLs before calling its file and
            // render interfaces, so "/Project/..." arrives here as "Project/...".
            // Accept both forms and map them to the mounted /Project package root.
            OutPath.erase(0, RelativeProjectPrefix.size());
        }
        else
        {
            while (!OutPath.empty() && OutPath.front() == '/')
                OutPath.erase(OutPath.begin());
        }

        if (OutPath.empty())
            return false;

        std::size_t SegmentStart = 0;
        for (std::size_t Index = 0; Index <= OutPath.size(); ++Index)
        {
            if (Index != OutPath.size() && OutPath[Index] != '/')
                continue;

            const std::string_view Segment(
                OutPath.data() + SegmentStart, Index - SegmentStart);
            if (Segment.empty() || Segment == "." || Segment == "..")
                return false;
            SegmentStart = Index + 1;
        }

        return true;
    }

    bool IsFourChannelTextureFormat(EPixelFormat Format)
    {
        return Format == EPixelFormat::RGBA8
            || Format == EPixelFormat::RGBA8Srgb
            || Format == EPixelFormat::BGRA8;
    }
}

FEngineSurfaceResourceProvider::FEngineSurfaceResourceProvider(
    const FString& InContentDirectory)
{
    const FContentStore& Store = FContentStore::Get();
    if (!Store.IsInitialized())
        return;
    if (InContentDirectory.IsEmpty())
    {
        bValid = true;
        return;
    }
    FString CanonicalDirectory;
    if (FFileSystem::GetCanonicalPath(InContentDirectory, CanonicalDirectory)
        && CanonicalDirectory == Store.GetContentRoot())
    {
        bValid = true;
    }
}

bool FEngineSurfaceResourceProvider::ResolveProjectAssetPath(
    const FString& Source,
    FString& OutPath) const
{
    OutPath.Empty();

    std::string RelativePath;
    if (!NormalizePackageRelativePath(Source, RelativePath))
        return false;

    OutPath = FString((
        std::string(FAssetManager::ProjectContentPackagePath)
        + "/" + RelativePath).c_str());
    return true;
}

bool FEngineSurfaceResourceProvider::LoadFile(
    const FString& Source,
    TArray<uint8_t>& OutData)
{
    OutData.Empty();
    if (!bValid)
        return false;

    std::string EngineRelativePath;
    if (NormalizeEngineContentPath(Source, EngineRelativePath))
    {
        const FString EngineDirectory = FConfigSystem::Get().GetEngineDirectory();
        if (EngineDirectory.IsEmpty())
            return false;

        const FString EngineContentDirectory = FPaths::Combine(
            EngineDirectory, FString("Content"));
        const FString AbsolutePath = FPaths::Combine(
            EngineContentDirectory, FString(EngineRelativePath.c_str()));
        if (!FFileSystem::ValidatePathWithinDirectory(
                EngineContentDirectory, AbsolutePath, nullptr))
        {
            return false;
        }

        uint64_t FileSize = 0;
        if (!FFileSystem::GetFileSize(AbsolutePath, FileSize)
            || FileSize == 0
            || FileSize > MaxSurfaceFileBytes
            || FileSize > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        {
            return false;
        }
        return FFileSystem::ReadFile(AbsolutePath, OutData, MaxSurfaceFileBytes);
    }

    std::string RelativePath;
    if (!NormalizePackageRelativePath(Source, RelativePath))
        return false;

    FContentStore& Store = FContentStore::Get();
    const FString VirtualPath(RelativePath.c_str());
    uint64_t FileSize = 0;
    if (!Store.GetFileSize(VirtualPath, FileSize)
        || FileSize == 0
        || FileSize > MaxSurfaceFileBytes
        || FileSize > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
    {
        return false;
    }

    return Store.ReadFile(VirtualPath, OutData, MaxSurfaceFileBytes);
}

bool FEngineSurfaceResourceProvider::LoadTexture(
    const FString& Source,
    FSurfaceTextureData& OutTexture)
{
    OutTexture.Size = FIntPoint();
    OutTexture.Pixels.Empty();
    OutTexture.Sampling = ESurfaceTextureSampling::Linear;
    if (!bValid)
        return false;

    // AssetManager and its object graph are Game-Thread owned. RmlUi requests
    // textures while documents/resources are loaded, not while draw packets are emitted.
    if (!FThreadContext::CheckGameThread(
            "FEngineSurfaceResourceProvider::LoadTexture"))
    {
        return false;
    }

    FString AssetPath;
    if (!ResolveProjectAssetPath(Source, AssetPath))
        return false;

    FString AssetError;
    RTexture2D* Texture =
        FAssetManager::Get().LoadAsset<RTexture2D>(AssetPath, &AssetError);
    if (!Texture || !Texture->HasSourceData()
        || !IsFourChannelTextureFormat(Texture->GetFormat()))
    {
        return false;
    }

    const uint32_t Width = Texture->GetWidth();
    const uint32_t Height = Texture->GetHeight();
    if (Width == 0 || Height == 0
        || Width > MaxSurfaceTextureDimension
        || Height > MaxSurfaceTextureDimension)
    {
        return false;
    }

    const uint64_t PixelByteCount =
        static_cast<uint64_t>(Width) * Height * 4u;
    const TArray<uint8_t>& SourcePixels = Texture->GetSourcePixels();
    if (PixelByteCount != static_cast<uint64_t>(SourcePixels.Num())
        || PixelByteCount > SurfaceMaxTextureDataBytes
        || PixelByteCount > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
    {
        return false;
    }

    OutTexture.Pixels.SetNum(static_cast<int32_t>(PixelByteCount));
    const bool bSourceIsBGRA = Texture->GetFormat() == EPixelFormat::BGRA8;
    const uint8_t* SourceData = SourcePixels.GetData();
    uint8_t* DestinationData = OutTexture.Pixels.GetData();

    // SurfaceCore's renderer uses premultiplied-alpha blending. Normalize both
    // supported source channel orders to premultiplied RGBA8 at this boundary.
    for (uint64_t PixelIndex = 0; PixelIndex < PixelByteCount; PixelIndex += 4)
    {
        const uint8_t* Pixel = SourceData + PixelIndex;
        const uint8_t Alpha = Pixel[3];
        const uint32_t Red = bSourceIsBGRA ? Pixel[2] : Pixel[0];
        const uint32_t Green = Pixel[1];
        const uint32_t Blue = bSourceIsBGRA ? Pixel[0] : Pixel[2];

        DestinationData[PixelIndex + 0] =
            static_cast<uint8_t>((Red * Alpha + 127u) / 255u);
        DestinationData[PixelIndex + 1] =
            static_cast<uint8_t>((Green * Alpha + 127u) / 255u);
        DestinationData[PixelIndex + 2] =
            static_cast<uint8_t>((Blue * Alpha + 127u) / 255u);
        DestinationData[PixelIndex + 3] = Alpha;
    }

    OutTexture.Size = FIntPoint(
        static_cast<int32>(Width),
        static_cast<int32>(Height));
    return true;
}
