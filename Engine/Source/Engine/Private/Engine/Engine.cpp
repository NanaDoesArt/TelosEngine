#include "Engine/Engine.h"
#include "GameFramework/World.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"
#include "Core.h"
#include "RHI/RHIDevice.h"
#include "Shaders.h"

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

    // Shaders is a required Engine dependency. Resolve its public provider API here
    // and inject that service into Surface; Surface never performs module discovery.
    FSurfaceApplication::Get().Initialize(
        GEngineRenderDevice.Get(),
        &GetShaderProgramFactory());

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
    Application.Tick(static_cast<float>(FrameTime.DeltaSeconds));

    TArray<FApplicationEvent> Events;
    Application.DrainEvents(Events);
    for (const FApplicationEvent& Event : Events)
    {
        OnApplicationEvent(Event);
    }

    if (World)
    {
        World->Tick(static_cast<float>(FrameTime.DeltaSeconds));
    }

    if (Application.IsExitRequested())
    {
        RequestExit();
    }
}

void REngine::OnApplicationEvent(const FApplicationEvent&)
{
}
