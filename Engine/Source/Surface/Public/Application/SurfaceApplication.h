#pragma once

#include "SurfaceAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"
#include "Window/SurfaceWindow.h"

class Surface_API FSurfaceApplication
{
public:
    // Explicit process-wide lifetime. Create() is idempotent; Get() requires Create().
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

    // Creates and attaches the native window, then registers the SurfaceWindow as a root.
    // The caller and application both retain a shared reference.
    bool AddWindow(const TSharedRef<SurfaceWindow>& Window, bool bShowImmediately = true);
    bool DestroyWindow(const TSharedRef<SurfaceWindow>& Window);

    SurfaceWindow* FindWindow(FWindowId Id) const;
    const TArray<TSharedPtr<SurfaceWindow>>& GetWindows() const { return Windows; }

    // Tick() pumps the platform and queues translated events here. Draining is explicit until
    // the widget input/focus dispatch contract is implemented.
    void DrainEvents(TArray<FApplicationEvent>& OutEvents);

    bool IsInitialized() const { return bInitialized; }

private:
    FSurfaceApplication() = default;
    ~FSurfaceApplication();

    TArray<TSharedPtr<SurfaceWindow>> Windows;
    TArray<FApplicationEvent> PendingEvents;
    bool bInitialized = false;
};
