#pragma once
#include "Window/SurfaceWindow.h"

class FSurfaceApplication
{
public:
    static void Create();
    static void Destroy();

    static FSurfaceApplication* Get();

public:
    void Initialize();
    void Shutdown();
    
    void Tick();

    void AddWindow(TSharedPtr<FWindow> Window);

    void DestroyWindow(TSharedPtr<FWindow> Window);

    bool IsInitialized() const { return bInitialized; }

private:
    FSurfaceApplication() = default;
    ~FSurfaceApplication() = default;

private:
    bool bInitialized = false;

    // Window management
};
