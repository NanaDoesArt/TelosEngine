#pragma once

#include "SurfaceAPI.h"
#include "Templates/SmartPointer.h"

class IRHIDevice;
class SurfaceWindow;

// Owns the RHI device and drives one window's frame: bind its window render target,
// clear it once, run the window's layer stack, and present at the end of the frame.
class Surface_API FSurfaceRenderer
{
public:
    FSurfaceRenderer();
    ~FSurfaceRenderer();

    FSurfaceRenderer(const FSurfaceRenderer&) = delete;
    FSurfaceRenderer& operator=(const FSurfaceRenderer&) = delete;

    bool Initialize();
    void Shutdown();

    bool IsInitialized() const;
    IRHIDevice* GetDevice() const { return Device.Get(); }

    bool InitializeWindow(SurfaceWindow& Window, uint32_t Width, uint32_t Height);
    void ShutdownWindow(SurfaceWindow& Window);

    void BeginFrame();
    void RenderWindow(SurfaceWindow& Window, float DeltaSeconds);
    void EndFrame();

private:
    bool EnsureDevice();

    TUniquePtr<IRHIDevice> Device;
};
