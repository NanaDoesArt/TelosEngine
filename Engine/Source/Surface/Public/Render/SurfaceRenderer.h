#pragma once

#include <cstdint>

#include "SurfaceAPI.h"

class FRenderDevice;
class IShaderProgramFactory;
class SurfaceWindow;

// Surface's per-window compositor. Engine supplies the RenderCore device and shader
// program provider; Surface owns window targets, ordered layers, and presentation.
class Surface_API FSurfaceRenderer
{
public:
    FSurfaceRenderer(FRenderDevice* InDevice, IShaderProgramFactory* InShaderPrograms);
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
    IShaderProgramFactory* ShaderPrograms = nullptr; // Non-owning; Engine supplies the provider.
};
