#include "RenderCore/RenderResource.h"

FRenderResource::~FRenderResource()
{
    Release();
}

void FRenderResource::Initialize()
{
    if (bInitialized)
    {
        return;
    }

    InitRHI();
    bInitialized = true;
}

void FRenderResource::Release()
{
    if (!bInitialized)
    {
        return;
    }

    ReleaseRHI();
    bInitialized = false;
}
