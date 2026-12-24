#include "Engine/Texture2D.h"

#include "Async/ThreadContext.h"
#include "Serialization.h"

#include <cstring>
#include <limits>

namespace
{
    constexpr uint32_t MaxTextureSourceBytes = 512u * 1024u * 1024u;

    uint32_t GetBytesPerPixel(EPixelFormat Format)
    {
        switch (Format)
        {
        case EPixelFormat::BGRA8:
        case EPixelFormat::RGBA8:
        case EPixelFormat::RGBA8Srgb:
            return 4;
        case EPixelFormat::RGBA16Float:
            return 8;
        case EPixelFormat::RGBA32Float:
            return 16;
        default:
            return 0;
        }
    }

    bool IsValidTexturePayload(
        uint32_t Width,
        uint32_t Height,
        EPixelFormat Format,
        uint32_t PixelDataSize)
    {
        if (Width == 0 || Height == 0
            || Width > std::numeric_limits<uint16_t>::max()
            || Height > std::numeric_limits<uint16_t>::max())
            return false;

        const uint32_t BytesPerPixel = GetBytesPerPixel(Format);
        if (BytesPerPixel == 0)
            return false;

        const uint64_t ExpectedSize =
            static_cast<uint64_t>(Width) * Height * BytesPerPixel;
        return ExpectedSize == PixelDataSize
            && ExpectedSize <= MaxTextureSourceBytes;
    }
}

RTexture2D::~RTexture2D()
{
    ReleaseResource();
}

bool RTexture2D::SetSourceData(
    uint32_t InWidth,
    uint32_t InHeight,
    EPixelFormat InFormat,
    const void* Pixels,
    uint32_t PixelDataSize)
{
    FThreadContext::CheckGameThread("RTexture2D::SetSourceData");
    if (!Pixels
        || !IsValidTexturePayload(InWidth, InHeight, InFormat, PixelDataSize))
        return false;

    TArray<uint8_t> NewPixels;
    NewPixels.SetNum(static_cast<int32_t>(PixelDataSize));
    std::memcpy(NewPixels.GetData(), Pixels, PixelDataSize);

    ReleaseResource();
    Width = InWidth;
    Height = InHeight;
    Format = InFormat;
    SourcePixels = eastl::move(NewPixels);
    return true;
}

bool RTexture2D::InitializeResource(FRenderDevice& Device)
{
    FThreadContext::CheckGameThread("RTexture2D::InitializeResource");
    if (IsResourceValid())
        return true;
    if (!HasSourceData()
        || !IsValidTexturePayload(
            Width, Height, Format, static_cast<uint32_t>(SourcePixels.Num())))
        return false;

    FTextureDesc Desc;
    Desc.Width = Width;
    Desc.Height = Height;
    Desc.Depth = 1;
    Desc.NumMips = 1;
    Desc.Format = Format;
    Desc.bSampleable = true;

    TSharedPtr<FTexture2D> NewTexture = MakeShared<FTexture2D>();
    if (!NewTexture->Create(Device, Desc)
        || !NewTexture->Update(
            0, 0, 0,
            static_cast<uint16_t>(Width),
            static_cast<uint16_t>(Height),
            SourcePixels.GetData(),
            static_cast<uint32_t>(SourcePixels.Num())))
    {
        return false;
    }

    Texture = eastl::move(NewTexture);
    return true;
}

void RTexture2D::ReleaseResource()
{
    FThreadContext::CheckGameThread("RTexture2D::ReleaseResource");
    Texture.Reset();
}

void RTexture2D::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    // RTexture2D was introduced with asset envelope v3 and has no legacy payload.
    if (Ar.GetFormatVersion() == 2)
    {
        Ar.SetError();
        return;
    }

    if (Ar.IsSaving()
        && !IsValidTexturePayload(
            Width, Height, Format, static_cast<uint32_t>(SourcePixels.Num())))
    {
        Ar.SetError();
        return;
    }

    Ar << Width;
    Ar << Height;
    Ar << Format;

    uint32_t PixelDataSize = Ar.IsSaving()
        ? static_cast<uint32_t>(SourcePixels.Num()) : 0;
    Ar << PixelDataSize;
    if (Ar.IsError())
        return;

    if (Ar.IsLoading())
    {
        ReleaseResource();
        if (PixelDataSize > MaxTextureSourceBytes
            || PixelDataSize > static_cast<uint32_t>(TArray<uint8_t>::MaxSize))
        {
            Ar.SetError();
            return;
        }
        SourcePixels.Empty();
        if (PixelDataSize > 0)
            SourcePixels.SetNum(static_cast<int32_t>(PixelDataSize));
    }
    else if (PixelDataSize != static_cast<uint32_t>(SourcePixels.Num()))
    {
        Ar.SetError();
        return;
    }

    if (PixelDataSize > 0)
        Ar.SerializeBytes(SourcePixels.GetData(), PixelDataSize);

    if (Ar.IsLoading() && !Ar.IsError()
        && !IsValidTexturePayload(Width, Height, Format, PixelDataSize))
        Ar.SetError();
}
