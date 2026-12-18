#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"
#include "Window/SurfaceWindow.h"

class FSurfaceRenderer;
class FSurfaceWindowManager;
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

    // Engine supplies the RenderCore device and shader-program provider. Surface borrows
    // both for window targets and composition; they must outlive this application.
    void Initialize(FRenderDevice* InDevice, IShaderProgramFactory* InShaderPrograms);
    void Shutdown();

    // Pumps platform events, updates render-target sizes, and routes input.
    void Tick();

    // Renders all registered windows inside the frame opened by Engine.
    // DeltaSeconds is used by animated layers.
    void Render(float DeltaSeconds);

    bool AddWindow(const TSharedRef<SurfaceWindow>& Window, bool bShowImmediately = true);
    bool DestroyWindow(const TSharedRef<SurfaceWindow>& Window);

    SurfaceWindow* FindWindow(FWindowId Id) const;
    const TArray<TSharedRef<SurfaceWindow>>& GetWindows() const { return Windows; }
    void DrainEvents(TArray<FApplicationEvent>& OutEvents);

    FSurfaceRenderer* GetSurfaceRenderer() const;
    FSurfaceWindowManager* GetWindowManager() const;
    FRenderDevice* GetRenderDevice() const;

    bool IsInitialized() const { return bInitialized; }
    bool IsExitRequested() const;

private:
    FSurfaceApplication() = default;
    ~FSurfaceApplication();

    TArray<TSharedRef<SurfaceWindow>> Windows;
    TArray<FApplicationEvent> PendingEvents;
    TUniquePtr<FSurfaceRenderer> SurfaceRenderer;
    TUniquePtr<FSurfaceWindowManager> WindowManager;
    bool bInitialized = false;
    bool bPreviousAutoExitOnWindowClose = true;
};
