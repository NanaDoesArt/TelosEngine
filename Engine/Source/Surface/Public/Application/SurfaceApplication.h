#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"
#include "Window/SurfaceWindow.h"

#include <functional>
#include <mutex>

class ISurfaceRenderer;
class FSurfaceRuntime;
class FSurfaceWindowManager;
class FSurfaceApplicationSystemProvider;
class FRenderDevice;
class IShaderProgramFactory;

class Surface_API FSurfaceApplication
{
public:
    static void Create();
    static void Destroy();
    static FSurfaceApplication& Get();

    FSurfaceApplication(const FSurfaceApplication&) = delete;
    FSurfaceApplication& operator=(const FSurfaceApplication&) = delete;
    FSurfaceApplication(FSurfaceApplication&&) = delete;
    FSurfaceApplication& operator=(FSurfaceApplication&&) = delete;

    // Engine supplies the shared RenderCore device; Surface owns window targets and presentation.
    // The executor must run the command synchronously on the Render Thread.
    // SurfaceRenderer owns GPU resources, so its creation and release use this path.
    using FRenderThreadExecutor = std::function<bool(std::function<void()>)>;
    void Initialize(
        FRenderDevice* InDevice,
        IShaderProgramFactory* ShaderPrograms,
        FRenderThreadExecutor ExecuteOnRenderThread);
    void Shutdown();

    void Tick();
    void Update();

    // Runs scene rendering followed by Surface composition under one render-state lock.
    void RenderFrame(
        float DeltaSeconds,
        const std::function<void()>& BeforeSurfaceRender,
        double* OutSurfaceRenderMs = nullptr);
    void Render(float DeltaSeconds);

    using FRenderStateLock = std::unique_lock<std::recursive_mutex>;
    FRenderStateLock LockRenderState()
    {
        return FRenderStateLock(RenderStateMutex);
    }

    bool AddWindow(const TSharedRef<SurfaceWindow>& Window, bool bShowImmediately = true);
    bool DestroyWindow(const TSharedRef<SurfaceWindow>& Window);

    SurfaceWindow* FindWindow(FWindowId Id) const;
    const TArray<TSharedRef<SurfaceWindow>>& GetWindows() const { return Windows; }

    // Pointer capture is requested by routed input recipients, but native pointer
    // state remains owned and applied by Surface.
    bool SetPointerCapture(FWindowId WindowId, bool bCapture);

    ISurfaceRenderer* GetSurfaceRenderer() const;
    FSurfaceRuntime* GetSurfaceRuntime() const;
    FSurfaceWindowManager* GetWindowManager() const;
    FRenderDevice* GetRenderDevice() const;

    bool IsInitialized() const { return bInitialized; }
    bool IsExitRequested() const;

private:
    FSurfaceApplication() = default;
    ~FSurfaceApplication();

    std::recursive_mutex RenderStateMutex;
    TArray<TSharedRef<SurfaceWindow>> Windows;
    FRenderDevice* Device = nullptr; // Borrowed from Engine.
    TUniquePtr<ISurfaceRenderer> SurfaceRenderer;
    FRenderThreadExecutor ExecuteOnRenderThread;
    TUniquePtr<FSurfaceWindowManager> WindowManager;
    TUniquePtr<FSurfaceApplicationSystemProvider> PlatformServices;
    TUniquePtr<FSurfaceRuntime> SurfaceRuntime;
    bool bInitialized = false;
    bool bPreviousAutoExitOnWindowClose = true;
};
