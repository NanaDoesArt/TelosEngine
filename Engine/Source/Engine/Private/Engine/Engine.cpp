#include "Engine/Engine.h"
#include "GameFramework/World.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"
#include "Core.h"
#include "RHI/RHIDevice.h"
#include "Modules/ModuleManager.h"
#include "RenderCore/ShaderProgramFactory.h"

// Default active gameplay world, mirroring Unreal's GWorld convention.
Engine_API RWorld* GWorld = nullptr;

namespace
{
    // The engine runtime owns the graphics device. Surface borrows it for window
    // targets and composition, and must be destroyed before the device is shut down.
    TUniquePtr<IRHIDevice> GEngineRenderDevice;
}

void REngine::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
}

void REngine::Init()
{
    FSurfaceApplication::Create();

    GEngineRenderDevice = CreateRHIDevice();
    if (GEngineRenderDevice.IsValid())
    {
        FRHIDeviceDesc DeviceDesc;
        DeviceDesc.GraphicsAPI = GetGraphicsAPI();
#if !defined(NDEBUG)
        DeviceDesc.bEnableDebug = true;
#endif
        DeviceDesc.bVSync = true;

        if (!GEngineRenderDevice->Initialize(DeviceDesc))
        {
            TELOS_LOG(LogCore, Error, "[Engine] Failed to initialize the RHI device.");
            GEngineRenderDevice.Reset();
        }
    }
    else
    {
        TELOS_LOG(LogCore, Error, "[Engine] No RHI backend is available.");
    }

    // Engine integrates the shader provider and injects it into Surface. The provider
    // is borrowed from the Shaders module and remains valid for the module lifetime.
    const TArray<IShaderProgramFactory*> ShaderProviders =
        FModuleManager::Get().GetModularFeatures<IShaderProgramFactory>();
    IShaderProgramFactory* ShaderPrograms = ShaderProviders.IsEmpty()
        ? nullptr
        : ShaderProviders[0];
    if (!ShaderPrograms)
    {
        TELOS_LOG(LogCore, Error, "[Engine] No shader-program provider is registered.");
    }

    FSurfaceApplication::Get().Initialize(GEngineRenderDevice.Get(), ShaderPrograms);

    World = NewObject<RWorld>(this);
    if (!World)
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the initial world.");
    }

    GWorld = World;
}

void REngine::Start()
{
    if (World)
    {
        World->BeginPlay();
    }
}

void REngine::Shutdown()
{
    // Surface releases every window target while both engine-owned services are alive.
    FSurfaceApplication::Destroy();

    if (GWorld == World)
    {
        GWorld = nullptr;
    }

    if (World)
    {
        Destroy(World);
        World = nullptr;
    }

    if (GEngineRenderDevice.IsValid())
    {
        GEngineRenderDevice->WaitIdle();
        GEngineRenderDevice->Shutdown();
        GEngineRenderDevice.Reset();
    }
}

void REngine::Tick(const FFrameTime& FrameTime)
{
    FSurfaceApplication& Application = FSurfaceApplication::Get();
    Application.Tick();

    TArray<FApplicationEvent> Events;
    Application.DrainEvents(Events);
    for (const FApplicationEvent& Event : Events)
    {
        OnApplicationEvent(Event);
    }

    const float DeltaSeconds = static_cast<float>(FrameTime.DeltaSeconds);
    if (World)
    {
        World->Tick(DeltaSeconds);
    }

    // Engine owns the frame boundary. Surface only submits its window composition
    // while the device frame is open.
    if (GEngineRenderDevice.IsValid() && GEngineRenderDevice->IsInitialized())
    {
        GEngineRenderDevice->BeginFrame();
        Application.Render(DeltaSeconds);
        GEngineRenderDevice->EndFrame();
    }

    if (Application.IsExitRequested())
    {
        RequestExit();
    }
}

void REngine::OnApplicationEvent(const FApplicationEvent& Event)
{
    if (World)
        World->DispatchInputEvent(Event);
}
