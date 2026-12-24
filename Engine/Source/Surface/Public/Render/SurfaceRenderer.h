#pragma once

#include <cstdint>
#include "SurfaceAPI.h"

class FRenderDevice;
class SurfaceWindow;

class Surface_API FSurfaceRenderer
{
public:
    explicit FSurfaceRenderer(FRenderDevice* InDevice);
    ~FSurfaceRenderer();

    FSurfaceRenderer(const FSurfaceRenderer&) = delete;
    FSurfaceRenderer& operator=(const FSurfaceRenderer&) = delete;

    bool Initialize();
    void Shutdown();
    bool IsInitialized() const;
    FRenderDevice* GetRenderDevice() const { return Device; }

    bool InitializeWindow(SurfaceWindow& Window, uint32_t Width, uint32_t Height);
    void ShutdownWindow(SurfaceWindow& Window);
    void RenderWindow(SurfaceWindow& Window, float DeltaSeconds);

private:
    FRenderDevice* Device = nullptr; // Non-owning; Engine controls its lifetime.
    uint64_t PerformanceDiagnosticFrame = 0;
};
