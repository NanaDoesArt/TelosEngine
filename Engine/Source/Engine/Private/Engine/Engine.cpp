#include "Engine/Engine.h"
#include "GameFramework/World.h"

#include "Application/SurfaceApplication.h"
#include "Application/ApplicationEvent.h"
#include "Core.h"
#include "RHI/RHIDevice.h"
#include "Rendering/ShaderCompiler.h"
#include "RenderCore/GPUResources.h"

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

    FSurfaceApplication::Get().Initialize(GEngineRenderDevice.Get());

    World = NewObject<RWorld>(this);
    if (!World)
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the initial world.");
    }

    GWorld = World;
}


bool REngine::CreateShaderProgram(
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    if (!GEngineRenderDevice.IsValid() || !GEngineRenderDevice->IsInitialized())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create shader program before the RHI device is initialized.");
        return false;
    }

    if (!FShaderCompiler::CompileProgramToBGFXBinaries(
        Desc.VertexShader,
        Desc.FragmentShader))
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Failed to compile shader program '{}'.",
            Desc.DebugName.IsEmpty() ? "Unnamed" : Desc.DebugName.CStr());
        return false;
    }

    // The binary buffers are deliberately local. IRHIDevice::CreateShaderProgram
    // consumes the bytes synchronously and the RenderCore wrapper owns the
    // resulting runtime resource, not the compiler output storage.
    FShaderProgramBinary Binary;
    if (!FShaderCompiler::LoadProgramBinary(
        Desc.VertexShader.OutputPath,
        Desc.FragmentShader.OutputPath,
        Binary))
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Failed to load compiled shader program '{}'.",
            Desc.DebugName.IsEmpty() ? "Unnamed" : Desc.DebugName.CStr());
        return false;
    }

    FRHIShaderProgramDesc RHIDesc;
    RHIDesc.VertexShaderData = Binary.VertexShader.GetData();
    RHIDesc.VertexShaderSize = static_cast<uint32_t>(Binary.VertexShader.Num());
    RHIDesc.FragmentShaderData = Binary.FragmentShader.GetData();
    RHIDesc.FragmentShaderSize = static_cast<uint32_t>(Binary.FragmentShader.Num());
    RHIDesc.DebugName = Desc.DebugName.IsEmpty() ? nullptr : Desc.DebugName.CStr();

    if (!OutProgram.Create(*GEngineRenderDevice, RHIDesc))
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] RHI failed to create shader program '{}'.",
            Desc.DebugName.IsEmpty() ? "Unnamed" : Desc.DebugName.CStr());
        return false;
    }

    return true;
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
    // Surface destroys every window target and pass while the device is still alive.
    FSurfaceApplication::Destroy();

    // Clear the global before destruction so teardown callbacks cannot observe a dying world.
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

    // Surface owns the pending queue. Drain it every frame and forward each event
    // through the engine extension point so an unhandled event cannot accumulate.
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
