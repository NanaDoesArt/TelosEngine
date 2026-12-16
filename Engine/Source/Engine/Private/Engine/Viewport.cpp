#include "Engine/Viewport.h"

#include "RenderCore/RenderTargetResource.h"

FViewport::FViewport(FRenderTargetResource* InResource)
{
    SetRenderTargetResource(InResource);
}

FViewport::~FViewport()
{
    Release();
    Resource = nullptr;
}

void FViewport::InitRHI()
{
    RenderTargetTexture = Resource ? Resource->GetColorTexture() : nullptr;
}

void FViewport::ReleaseRHI()
{
    RenderTargetTexture = nullptr;
}

void FViewport::SetRenderTargetResource(FRenderTargetResource* InResource)
{
    if (Resource == InResource)
    {
        return;
    }

    Release();
    Resource = InResource;

    if (!Resource)
    {
        SizeX = 0;
        SizeY = 0;
        Rect = FIntRect();
        return;
    }

    SetInitialSizeAndPosition(Resource->GetWidth(), Resource->GetHeight());
    Rect = Resource->GetRect();
    Initialize();
}

void FViewport::SetInitialSizeAndPosition(
    uint32_t InSizeX,
    uint32_t InSizeY,
    int32_t InPositionX,
    int32_t InPositionY)
{
    SizeX = InSizeX;
    SizeY = InSizeY;
    InitialPositionX = InPositionX;
    InitialPositionY = InPositionY;
}

void FViewport::Resize(uint32_t InSizeX, uint32_t InSizeY)
{
    SizeX = InSizeX;
    SizeY = InSizeY;

    if (Rect.IsEmpty())
    {
        return;
    }

    if (SizeX == 0 || SizeY == 0)
    {
        Rect = FIntRect();
        return;
    }

    if (Rect.Min.X < 0)
    {
        Rect.Min.X = 0;
    }
    if (Rect.Min.Y < 0)
    {
        Rect.Min.Y = 0;
    }
    if (Rect.Max.X > static_cast<int32_t>(SizeX))
    {
        Rect.Max.X = static_cast<int32_t>(SizeX);
    }
    if (Rect.Max.Y > static_cast<int32_t>(SizeY))
    {
        Rect.Max.Y = static_cast<int32_t>(SizeY);
    }

    if (Rect.Min.X >= Rect.Max.X || Rect.Min.Y >= Rect.Max.Y)
    {
        Rect = FIntRect();
    }
}

bool FViewport::IsValid() const
{
    return Resource != nullptr
        && Resource->IsValid()
        && IsInitialized()
        && SizeX > 0
        && SizeY > 0
        && !Rect.IsEmpty();
}

void FViewport::SetRect(const FIntRect& InRect)
{
    Rect = InRect;
}

bool FViewport::Contains(const FIntPoint& TargetPoint) const
{
    return Rect.Contains(TargetPoint);
}

bool FViewport::MapWindowPoint(
    float WindowX,
    float WindowY,
    uint32_t WindowWidth,
    uint32_t WindowHeight,
    FVector2D& OutViewportPoint) const
{
    if (SizeX == 0 || SizeY == 0 || WindowWidth == 0 || WindowHeight == 0)
    {
        return false;
    }

    const float ScaleX = static_cast<float>(SizeX) / static_cast<float>(WindowWidth);
    const float ScaleY = static_cast<float>(SizeY) / static_cast<float>(WindowHeight);
    return MapTargetPoint(WindowX * ScaleX, WindowY * ScaleY, OutViewportPoint);
}

bool FViewport::MapTargetPoint(float TargetX, float TargetY, FVector2D& OutViewportPoint) const
{
    if (TargetX < static_cast<float>(Rect.Min.X)
        || TargetX >= static_cast<float>(Rect.Max.X)
        || TargetY < static_cast<float>(Rect.Min.Y)
        || TargetY >= static_cast<float>(Rect.Max.Y))
    {
        return false;
    }

    OutViewportPoint.X = TargetX - static_cast<float>(Rect.Min.X);
    OutViewportPoint.Y = TargetY - static_cast<float>(Rect.Min.Y);
    return true;
}
