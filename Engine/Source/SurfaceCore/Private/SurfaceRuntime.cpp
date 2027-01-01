#include "Content/SurfaceRuntime.h"

#include "SurfaceRuntimeBackend.h"

class FSurfaceRuntimeImpl
{
public:
    FSurfaceRuntimeImpl()
        : Backend(CreateRmlUISurfaceRuntimeBackend())
    {
    }

    bool Initialize()
    {
        return Backend && Backend->Initialize();
    }

    void Shutdown()
    {
        if (Backend)
            Backend->Shutdown();
    }

    bool IsInitialized() const
    {
        return Backend && Backend->IsInitialized();
    }

    ISurfaceContext* CreateContext(const FSurfaceContextDesc& Desc)
    {
        return Backend ? Backend->CreateContext(Desc) : nullptr;
    }

    bool DestroyContext(ISurfaceContext& Context)
    {
        return Backend && Backend->DestroyContext(Context);
    }

    bool CollectReleasedResources(FSurfaceDrawList& OutReleasedResources)
    {
        OutReleasedResources.Reset();
        return Backend && Backend->CollectReleasedResources(OutReleasedResources);
    }

    void SetResourceProvider(ISurfaceResourceProvider* Provider)
    {
        if (Backend)
            Backend->SetResourceProvider(Provider);
    }

    void SetPlatformServices(ISurfacePlatformServices* Services)
    {
        if (Backend)
            Backend->SetPlatformServices(Services);
    }

    bool LoadFontFace(const FString& Path, bool bFallback)
    {
        return Backend && Backend->LoadFontFace(Path, bFallback);
    }

private:
    TUniquePtr<ISurfaceRuntimeBackend> Backend;
};

FSurfaceRuntime::FSurfaceRuntime()
    : Impl(new FSurfaceRuntimeImpl())
{
}

FSurfaceRuntime::~FSurfaceRuntime()
{
    Shutdown();
}

bool FSurfaceRuntime::Initialize()
{
    return Impl && Impl->Initialize();
}

void FSurfaceRuntime::Shutdown()
{
    if (Impl)
        Impl->Shutdown();
}

bool FSurfaceRuntime::IsInitialized() const
{
    return Impl && Impl->IsInitialized();
}

ISurfaceContext* FSurfaceRuntime::CreateContext(const FSurfaceContextDesc& Desc)
{
    return Impl ? Impl->CreateContext(Desc) : nullptr;
}

bool FSurfaceRuntime::DestroyContext(ISurfaceContext& Context)
{
    return Impl && Impl->DestroyContext(Context);
}

bool FSurfaceRuntime::CollectReleasedResources(FSurfaceDrawList& OutReleasedResources)
{
    OutReleasedResources.Reset();
    return Impl && Impl->CollectReleasedResources(OutReleasedResources);
}

void FSurfaceRuntime::SetResourceProvider(ISurfaceResourceProvider* Provider)
{
    if (Impl)
        Impl->SetResourceProvider(Provider);
}

void FSurfaceRuntime::SetPlatformServices(ISurfacePlatformServices* Services)
{
    if (Impl)
        Impl->SetPlatformServices(Services);
}

bool FSurfaceRuntime::LoadFontFace(const FString& Path, bool bFallback)
{
    return Impl && Impl->LoadFontFace(Path, bFallback);
}
