#pragma once

#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Rendering/SurfaceTextureSampling.h"
#include "SurfaceCoreLimits.h"

#include <cstdint>

// CPU-side geometry owned by SurfaceCore. Vertex colors and texture pixels use
// premultiplied alpha and RGBA8 respectively. Texture payloads are bounded by
// SurfaceMaxTextureDataBytes.
struct FSurfaceVertex
{
    float Position[2] = {};
    uint8_t Color[4] = { 255, 255, 255, 255 };
    float UV[2] = {};
};

struct FSurfaceGeometry
{
    uint64_t Handle = 0;
    TArray<FSurfaceVertex> Vertices;
    TArray<uint32_t> Indices;
};

struct FSurfaceTextureResource
{
    uint64_t Handle = 0;
    FIntPoint Size;
    TArray<uint8_t> Pixels;
    ESurfaceTextureSampling Sampling = ESurfaceTextureSampling::Linear;
};

struct FSurfaceDrawCommand
{
    uint64_t Geometry = 0;
    uint64_t Texture = 0;
    float Translation[2] = {};
    float Transform[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    bool bScissorEnabled = false;
    FIntRect ScissorRect;
};

// A self-contained CPU draw packet. Resource payloads are included only when
// first referenced by this list; the renderer retains GPU copies by stable handle.
struct FSurfaceDrawList
{
    TArray<FSurfaceDrawCommand> Commands;
    TArray<FSurfaceGeometry> Geometries;
    TArray<FSurfaceTextureResource> Textures;
    TArray<uint64_t> ReleasedGeometries;
    TArray<uint64_t> ReleasedTextures;

    void Reset()
    {
        Commands.Empty();
        Geometries.Empty();
        Textures.Empty();
        ReleasedGeometries.Empty();
        ReleasedTextures.Empty();
    }

    bool HasGeometry(uint64_t Handle) const
    {
        for (const FSurfaceGeometry& Geometry : Geometries)
            if (Geometry.Handle == Handle)
                return true;
        return false;
    }

    bool HasTexture(uint64_t Handle) const
    {
        for (const FSurfaceTextureResource& Texture : Textures)
            if (Texture.Handle == Handle)
                return true;
        return false;
    }
};
