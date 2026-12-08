#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"
#include "Window/SurfaceWindow.h"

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

    void Initialize();
    void Shutdown();
    void Tick();

    bool AddWindow(const TSharedRef<SurfaceWindow>& Window, bool bShowImmediately = true);
    bool DestroyWindow(const TSharedRef<SurfaceWindow>& Window);

    SurfaceWindow* FindWindow(FWindowId Id) const;
    const TArray<TSharedRef<SurfaceWindow>>& GetWindows() const { return Windows; }
    void DrainEvents(TArray<FApplicationEvent>& OutEvents);

    bool IsInitialized() const { return bInitialized; }
    bool IsExitRequested() const;

private:
    FSurfaceApplication() = default;
    ~FSurfaceApplication();

    TArray<TSharedRef<SurfaceWindow>> Windows;
    TArray<FApplicationEvent> PendingEvents;
    bool bInitialized = false;
    bool bPreviousAutoExitOnWindowClose = true;
};
