#include "Render/SurfaceCompositor.h"

#include "Core.h"
#include "RenderCore/RenderDevice.h"

void FSurfaceCompositor::AddLayer(ISurfaceRenderLayer* Layer)
{
    if (!Layer || ContainsLayer(Layer))
        return;

    int32_t InsertIndex = Layers.Num();
    for (int32_t Index = 0; Index < Layers.Num(); ++Index)
    {
        if (Layer->GetSortOrder() < Layers[Index]->GetSortOrder())
        {
            InsertIndex = Index;
            break;
        }
    }

    Layers.Emplace(nullptr);
    for (int32_t Index = Layers.Num() - 1; Index > InsertIndex; --Index)
        Layers[Index] = Layers[Index - 1];
    Layers[InsertIndex] = Layer;
}

bool FSurfaceCompositor::RemoveLayer(ISurfaceRenderLayer* Layer)
{
    for (int32_t Index = 0; Index < Layers.Num(); ++Index)
    {
        if (Layers[Index] == Layer)
        {
            Layers.RemoveAt(Index);
            return true;
        }
    }
    return false;
}

void FSurfaceCompositor::RemoveAllLayers()
{
    Layers.Empty();
}

bool FSurfaceCompositor::ContainsLayer(const ISurfaceRenderLayer* Layer) const
{
    for (const ISurfaceRenderLayer* Existing : Layers)
        if (Existing == Layer)
            return true;
    return false;
}

bool FSurfaceCompositor::HasOpaqueFullscreenBase(const FSurfaceRenderContext& Context) const
{
    const TArray<ISurfaceRenderLayer*> LayerSnapshot = Layers;
    return HasOpaqueFullscreenBase(Context, LayerSnapshot);
}

bool FSurfaceCompositor::HasOpaqueFullscreenBase(
    const FSurfaceRenderContext& Context,
    const TArray<ISurfaceRenderLayer*>& LayerSnapshot) const
{
    // Coverage queries are virtual callbacks too. A layer may unregister itself
    // while answering; continue to the next still-registered snapshot entry.
    for (ISurfaceRenderLayer* Layer : LayerSnapshot)
    {
        if (!Layer || !ContainsLayer(Layer))
            continue;

        const bool bCoversSurface = Layer->CoversSurfaceOpaque(Context);
        if (ContainsLayer(Layer))
            return bCoversSurface;
    }
    return false;
}

void FSurfaceCompositor::Render(FSurfaceRenderContext& Context)
{
    if (bRendering)
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Ignored a re-entrant compositor Render call.");
        return;
    }

    struct FRenderingGuard
    {
        bool& bRendering;
        explicit FRenderingGuard(bool& InFlag) : bRendering(InFlag) { bRendering = true; }
        ~FRenderingGuard() { bRendering = false; }
    } RenderingGuard(bRendering);

    FRenderDevice* Device = Context.Target.GetRenderDevice();
    if (!Device || !Device->IsInitialized())
        return;

    // Layer callbacks may add or remove composition members. Render only the
    // ordered membership captured at frame start, checking live registration
    // before every dereference. Additions therefore begin on the next frame.
    const TArray<ISurfaceRenderLayer*> LayerSnapshot = Layers;
    const bool bSkipBackgroundClear =
        HasOpaqueFullscreenBase(Context, LayerSnapshot);

    int32_t FirstLayerIndex = -1;
    int32_t LastLayerIndex = -1;
    for (int32_t Index = 0; Index < LayerSnapshot.Num(); ++Index)
    {
        ISurfaceRenderLayer* Layer = LayerSnapshot[Index];
        if (!Layer || !ContainsLayer(Layer))
            continue;
        if (FirstLayerIndex < 0)
            FirstLayerIndex = Index;
        LastLayerIndex = Index;
    }

    const bool bHasLayers = LastLayerIndex >= 0;
    RenderGraph.ReleaseAll();
    FRDGTextureRef Output = RenderGraph.RegisterExternalRenderTarget(Context.Target);
    if (!Output)
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Failed to register the window output with RDG.");
        return;
    }

    if (!bSkipBackgroundClear || !bHasLayers)
    {
        FRDGPassDesc ClearPass;
        ClearPass.Name = "SurfaceBackgroundClear";
        ClearPass.Type = ERDGPassType::Graphics;
        FRDGTextureAccess& ColorAccess = ClearPass.Textures.Emplace();
        ColorAccess.Texture = Output;
        ColorAccess.Access = ERDGResourceAccess::Write;
        ColorAccess.State = ERHIResourceState::ShaderResource;
        ClearPass.Execute.BindLambda(
            [&Context, Output, bPresent = !bHasLayers](FRDGPassContext& PassContext)
            {
                FRenderTargetResource* Target = PassContext.GetRenderTargetResource(Output);
                if (!Target || !Target->GetPrimaryPass())
                    return false;
                Target->GetPrimaryPass()->SetClearColor(Context.BackgroundColor);
                if (!PassContext.BeginRenderPass(Output, Target->GetRect(), true))
                    return false;
                return PassContext.EndRenderPass(bPresent);
            });
        if (!RenderGraph.AddPass(ClearPass))
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Failed to add the background clear pass to RDG.");
            RenderGraph.ReleaseAll();
            return;
        }
    }

    for (int32_t Index = 0; Index < LayerSnapshot.Num(); ++Index)
    {
        ISurfaceRenderLayer* Layer = LayerSnapshot[Index];
        if (!Layer || !ContainsLayer(Layer))
            continue;

        bool bHasLaterLayer = false;
        for (int32_t LaterIndex = Index + 1;
             LaterIndex < LayerSnapshot.Num(); ++LaterIndex)
        {
            ISurfaceRenderLayer* LaterLayer = LayerSnapshot[LaterIndex];
            if (LaterLayer && ContainsLayer(LaterLayer))
            {
                bHasLaterLayer = true;
                break;
            }
        }
        const bool bFinalLayer = !bHasLaterLayer;
        const bool bClearBeforeDraw = bSkipBackgroundClear && Index == FirstLayerIndex;
        const FString LayerName(Layer->GetLayerName());

        if (!Layer->AddToRenderGraph(
            RenderGraph, Context, Output, bFinalLayer, bClearBeforeDraw))
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Layer '{}' failed to append its RDG composition pass.",
                LayerName.CStr());
            RenderGraph.ReleaseAll();
            return;
        }
    }

    const bool bExecuted = RenderGraph.Execute(*Device);
    RenderGraph.ReleaseAll();
    if (!bExecuted)
        TELOS_LOG(LogCore, Warning, "[Surface] Window composition RDG execution failed.");
}
