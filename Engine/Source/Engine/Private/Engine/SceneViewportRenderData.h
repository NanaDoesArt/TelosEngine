#pragma once

#include "Engine/SceneViewport.h"
#include "Renderer/SceneView.h"
#include "Containers/Array.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

struct FSceneViewportRenderData
{
    uint64_t SceneId = 0;
    uint64_t ViewportGeneration = 0;
    double TimeSeconds = 0.0;
    FSceneView View;
    bool bHasView = false;
    bool bRenderEnabled = true;
};

struct FPreparedSceneViewport
{
    TSharedRef<FSceneViewport> Viewport;
    FSceneViewportRenderData RenderData;

    FPreparedSceneViewport(
        const TSharedRef<FSceneViewport>& InViewport,
        const FSceneViewportRenderData& InRenderData)
        : Viewport(InViewport), RenderData(InRenderData)
    {
    }
};

struct FPreparedSceneFrame
{
    TArray<FPreparedSceneViewport> Viewports;
};
