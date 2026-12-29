#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"
#include "Window/SurfaceWindow.h"

#include <functional>
#include <mutex>

class FSurfaceRenderer;
class FSurfaceWindowManager;
class FRenderDevice;
class FUIManager;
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

    // Engine supplies the RenderCore device; Surface borrows it for window targets.
    void Initialize(FRenderDevice* InDevice, IShaderProgramFactory* ShaderPrograms);
    void Shutdown();

    // Pumps platform events, updates render-target sizes, and routes input.
    void Tick();

    // Advance document/layout state after gameplay ticks and before frame submission.
    void Update();

    // Execute scene rendering and Surface composition as one serialized render-state
    // operation. The callback runs immediately before the window compositor.
    void RenderFrame(
        float DeltaSeconds,
        const std::function<void()>& BeforeSurfaceRender,
        double* OutSurfaceRenderMs = nullptr);
    // Renders all registered windows inside a serialized render-state operation.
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
    void DrainEvents(TArray<FApplicationEvent>& OutEvents);

    FSurfaceRenderer* GetSurfaceRenderer() const;
    FSurfaceWindowManager* GetWindowManager() const;
    FRenderDevice* GetRenderDevice() const;
    FUIManager* GetUIManager() const;

    bool IsInitialized() const { return bInitialized; }
    bool IsExitRequested() const;

private:
    FSurfaceApplication() = default;
    ~FSurfaceApplication();

    std::recursive_mutex RenderStateMutex;
    TArray<TSharedRef<SurfaceWindow>> Windows;
    TArray<FApplicationEvent> PendingEvents;
    TUniquePtr<FSurfaceRenderer> SurfaceRenderer;
    TUniquePtr<FSurfaceWindowManager> WindowManager;
    TUniquePtr<FUIManager> UIManager;
    bool bInitialized = false;
    bool bPreviousAutoExitOnWindowClose = true;
};
