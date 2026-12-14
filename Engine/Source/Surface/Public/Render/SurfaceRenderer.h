#pragma once

#include <cstdint>

#include "SurfaceAPI.h"

class IRHIDevice;
class SurfaceWindow;

// Surface's per-window compositor. The engine owns the RHI device and supplies it;
// Surface owns window targets, ordered layers, and presentation scheduling.
class Surface_API FSurfaceRenderer
{
public:
    explicit FSurfaceRenderer(IRHIDevice* InDevice);
    ~FSurfaceRenderer();

    FSurfaceRenderer(const FSurfaceRenderer&) = delete;
    FSurfaceRenderer& operator=(const FSurfaceRenderer&) = delete;

    bool Initialize();
    void Shutdown();

    bool IsInitialized() const;
    IRHIDevice* GetDevice() const { return Device; }

    bool InitializeWindow(SurfaceWindow& Window, uint32_t Width, uint32_t Height);
    void ShutdownWindow(SurfaceWindow& Window);

    void BeginFrame();
    void RenderWindow(SurfaceWindow& Window, float DeltaSeconds);
    void EndFrame();

private:
    IRHIDevice* Device = nullptr; // Non-owning; Engine controls its lifetime.
};
